#include <windows.h>
DWORD CombinedTestNow();
#define GetTickCount CombinedTestNow
#include "net/multiplayer_replay.cpp"
#undef GetTickCount
#include "npc_lifecycle_test_stubs.h"
#include <cassert>
#include <filesystem>
#include <vector>
#include <cstdio>
namespace {
uint32_t now=1000,generation=2,playerSource=0,npcSource=0;
uint32_t alienSource=0;bool alienIdle=true;
uint32_t hidingSource=0;bool hidingIdle=true;
uint32_t killSource=0;bool killIdle=true;
uint32_t doorSource=0,worldSource=0;bool doorIdle=true,worldIdle=true;
aimp::DoorChannelReplaySnapshot door;
aimp::WorldChannelReplaySnapshot world;
aimp::HidingKillReplaySnapshot kill;
aimp::HidingReplaySnapshot hiding;
aimp::AlienChannelReplaySnapshot alien;
aimp::PlayerChannelReplayStatus player;
aimp::NpcPositionReplayStatus npc;
aimp::FullPlayerRemoteSnapshot native;
aimp::FullPlayerRetirementSnapshot retirement;
unsigned playerPrepared=0,npcPrepared=0;
bool preloadActive=false,preloadHeld=false,preloadFailed=false,preloadCommitted=false;
bool preloadWorldReady=true,preloadReceipt=false;uint32_t preloadReadyAt=0;
bool scriptsIdle=true,preloadCancelAllowed=true;
bool catalogAllowed=true,catalogCommitAllowed=true,catalogFinish=true,catalogRoots=true,bootstrapKeyAvailable=true;
bool catalogCommitted=false;unsigned catalogReserves=0,catalogCommits=0,catalogFinishes=0,catalogCancels=0;
aimp::FullPlayerCatalogLoadReservation catalogKey{};
aimp::NpcReplicaBootstrapKey bootstrapKey{};
uint32_t preloadGeneration=0;unsigned preloadLoads=0;
bool pairedBusy=false,headingAvailable=true;uint32_t npcOwners=0,spawnRequested=0,npcLocalActors=8;
bool recordedLoadAllowed=true,recordedLoadFinished=true,recordedLoadReady=true;
unsigned recordedArms=0;
bool playerInstallAvailable=true;uint32_t coldInstallMs=0;
bool sourceReady=true,sourceHeld=false,sourceCommit=true,sourceCancel=true,killStart=true;
bool sourceAbsent=true,initialAbsenceWritten=true;
bool alienPrepareFails=false;
unsigned authoredRequests=0,authoredCancels=0;
const char* authoredResult="authored_spawn_queued";
aimp::AuthoredAlienRecordingSnapshot authored;
const char* sourceFailure=nullptr;unsigned sourcePrepares=0,sourceCommits=0,sourceCancels=0;uint32_t sourceReservedAt=0;
std::vector<char> cleanup;
std::string directory;
}
DWORD CombinedTestNow(){return now;}
namespace aimp {
Config& Config::Get(){static Config config;return config;}
std::string ModuleDir(){return directory;}
uint32_t CharacterSpawnGeneration(){return generation;}
CharacterSpawnSnapshot CharacterSpawnGetSnapshot(){CharacterSpawnSnapshot value;value.requestedId=spawnRequested;return value;}
FullPlayerRemoteSnapshot FullPlayerRemoteGetSnapshot(){return native;}
FullPlayerRetirementSnapshot FullPlayerRetirementRead(){return retirement;}
bool FullPlayerCopyInstall(){now+=coldInstallMs;coldInstallMs=0;return playerInstallAvailable;}
FullPlayerThrownSnapshot FullPlayerThrownRead(){return {};}
FullPlayerExplosionSnapshot FullPlayerExplosionRead(){return {};}
bool NpcPairedNativeBusy(){return pairedBusy;}
NpcReplicaNativeSnapshot NpcReplicaNativeRead(){NpcReplicaNativeSnapshot value;value.activeOwners=npcOwners;
    value.available=value.headingAvailable=true;value.movingHeadingAvailable=headingAvailable;return value;}
CheckpointSnapshot CheckpointRead(){CheckpointSnapshot state;state.valid=state.catalogReady=true;state.currentSlot=1;return state;}
const char* CheckpointIdentityRead(load_wire::Identity& identity,bool){for(auto* d:{&identity.executable,&identity.module,&identity.archive,&identity.checkpoint})d->fill(1);return "verified";}
bool CheckpointReplayBindSource(uint32_t start,uint32_t gen){return start==now&&gen==generation;}
bool CheckpointReplaySealSource(uint32_t start){return start==playerSource;}
const char* CheckpointReplayIdentityRead(load_wire::Identity& identity){return CheckpointIdentityRead(identity,false);}
bool CheckpointReplayLoadArm(uint32_t start,uint32_t gen,uint32_t next){assert(start==playerSource&&gen==generation&&next==generation+1&&preloadActive);++recordedArms;return recordedLoadAllowed;}
void CheckpointReplayCancelBeforeDispatch(){}
void CheckpointReplayAbandonLoad(){}
bool CheckpointReplayLoadFinish(uint32_t start,uint32_t gen){assert(start==playerSource&&gen==generation);return recordedLoadFinished;}
bool CheckpointReplayLoadReady(uint32_t start,uint32_t gen){assert(start==playerSource&&gen==generation);return recordedLoadReady;}
std::string CheckpointReplayJson(){return "{}";}
LoadChannelSnapshot LoadChannelRead(){return {};}
DoorChannelSnapshot DoorChannelRead(){return {};}
DoorChannelReplaySnapshot DoorChannelReplayRead(){return door;}
WorldChannelReplaySnapshot WorldChannelReplayRead(){return world;}
bool DoorChannelReplayRetireReady(){return doorIdle;}
bool WorldChannelReplayRetireReady(){return worldIdle;}
bool WorldChannelSourceRetired(){return worldIdle;}
std::string WorldChannelReplayJson(){return "{}";}
NpcPositionChannelSnapshot NpcPositionChannelRead(){NpcPositionChannelSnapshot state;state.enabled=state.scopeReady=true;state.localActors=npcLocalActors;return state;}
PlayerChannelReplayStatus PlayerChannelReplayRead(){return player;}
NpcPositionReplayStatus NpcPositionReplayRead(){return npc;}
bool NpcPositionReplayPrimeLoad(uint32_t source,uint32_t next){
    assert(source==playerSource&&source==npcSource&&next==generation+1);
    preloadActive=true;preloadReceipt=false;preloadReadyAt=0;preloadGeneration=next;bootstrapKey={0xfffffffffffffff0ULL,22,33,1,next,true};return true;
}
bool NpcPositionReplayBootstrapActive(){return preloadActive;}
bool NpcPositionReplayBootstrapKeyRead(NpcReplicaBootstrapKey& out){out={};if(!preloadActive||!bootstrapKeyAvailable)return false;out=bootstrapKey;return true;}
bool FullPlayerEquipmentRetiredCatalog(uint64_t serial,uintptr_t& own,uintptr_t& shared){
    own=shared=0;if(!catalogRoots||!serial||serial!=retirement.consumedSerial)return false;own=0x100;shared=0x200;return true;}
bool CatalogSame(const FullPlayerCatalogLoadReservation& a,const FullPlayerCatalogLoadReservation& b){return
    a.retiredSerial==b.retiredSerial&&a.host==b.host&&a.hostNonce==b.hostNonce&&a.clientNonce==b.clientNonce&&
    a.loadSequence==b.loadSequence&&a.oldGeneration==b.oldGeneration&&a.nextGeneration==b.nextGeneration&&
    a.privateCatalog==b.privateCatalog&&a.sharedCatalog==b.sharedCatalog;}
bool FullPlayerCatalogLifetimePrepareLoad(const FullPlayerCatalogLoadReservation& key){
    assert(preloadActive&&!preloadLoads&&key.retiredSerial==retirement.consumedSerial&&key.host==bootstrapKey.host&&
        key.hostNonce==bootstrapKey.hostNonce&&key.clientNonce==bootstrapKey.clientNonce&&key.loadSequence==bootstrapKey.sequence&&
        key.oldGeneration==generation&&key.nextGeneration==bootstrapKey.generation&&key.privateCatalog==0x100&&key.sharedCatalog==0x200);
    ++catalogReserves;if(!catalogAllowed)return false;catalogKey=key;return true;}
bool FullPlayerCatalogLifetimeCommitLoad(const FullPlayerCatalogLoadReservation& key){
    assert(CatalogSame(key,catalogKey)&&!catalogCommitted&&!preloadLoads);++catalogCommits;
    if(!catalogCommitAllowed)return false;catalogCommitted=true;return true;}
bool FullPlayerCatalogLifetimeFinishLoad(const FullPlayerCatalogLoadReservation& key){
    assert(CatalogSame(key,catalogKey)&&catalogCommitted&&generation==key.nextGeneration&&preloadHeld&&preloadReceipt);
    ++catalogFinishes;return catalogFinish;}
void FullPlayerCatalogLifetimeCancelLoad(const FullPlayerCatalogLoadReservation& key){
    if(CatalogSame(key,catalogKey)&&!catalogCommitted&&key.retiredSerial){++catalogCancels;catalogKey={};}}
NpcReplicaBootstrapSnapshot NpcReplicaBootstrapRead(){NpcReplicaBootstrapSnapshot s;s.active=preloadActive;s.held=preloadHeld?8:0;s.worldReady=preloadReceipt;s.worldReadyAt=preloadReadyAt;return s;}
bool NpcReplicaBootstrapScriptsIdle(){return scriptsIdle;}
bool NpcPositionReplayBootstrapWorldReady(){
    if(!preloadActive||preloadFailed||generation!=bootstrapKey.generation||!CheckpointWorldReady(generation))return false;
    if(!preloadReceipt){preloadReceipt=true;preloadReadyAt=now;}return true;
}
bool NpcPositionReplayBootstrapIdle(){return preloadActive&&preloadReceipt&&preloadHeld&&!preloadCommitted;}
bool NpcPositionReplayBootstrapFailed(){return preloadFailed;}
bool NpcPositionReplayBootstrapCommit(){if(!preloadHeld||!preloadReceipt)return false;preloadCommitted=true;return true;}
bool NpcPositionReplayBootstrapCancel(){if(!preloadCancelAllowed)return false;preloadActive=preloadHeld=preloadFailed=preloadCommitted=preloadReceipt=false;return true;}
const char* CheckpointLoadSlot(unsigned slot){assert(slot==1&&preloadActive&&!preloadLoads);if(retirement.consumedSerial)assert(catalogCommitted);++preloadLoads;return "native_load_requested";}
bool CheckpointWorldReady(uint32_t target){return generation==target&&preloadHeld&&preloadWorldReady;}
AlienChannelReplaySnapshot AlienChannelReplayRead(){return alien;}
HidingReplaySnapshot HidingChannelReplayRead(){return hiding;}
HidingKillReplaySnapshot HidingKillChannelReplayRead(){return kill;}
bool HidingKillChannelRetireReady(){return killIdle;}
bool HidingKillChannelSourceRetired(){return killIdle;}
bool AlienChannelSourceActionsEnded(){return alienIdle;}
bool NpcPositionSourceActionsEnded(){return !pairedBusy;}
bool PlayerHidingNativeSourceCurrent(PlayerHidingState& out,uint32_t*){out={};out.revision=1;return hidingIdle;}
std::string HidingKillChannelJson(){return "{}";}
bool HidingChannelRetireReady(){return hidingIdle;}
std::string HidingChannelJson(){return "{}";}
bool AlienChannelRetireReady(){return alienIdle;}
bool AlienChannelRecordAdmissionActive(){return sourceHeld;}
bool AlienChannelRecordAdmissionIdle(){return sourceHeld;}
const char* AlienChannelRecordPrepare(bool requireAbsent){
    if(requireAbsent&&!sourceAbsent)return "alien_record_spawn_requires_absent_source";
    ++sourcePrepares;if(sourceFailure)return sourceFailure;
    if(!sourceHeld){sourceHeld=true;sourceReservedAt=now;}return sourceReady?"ready":"pending";
}
bool AlienChannelRecordingSpawnReady(uint32_t process,uint32_t gen,uint32_t clock){
    assert(process==GetCurrentProcessId()&&gen==generation&&clock==alienSource&&!sourceHeld);
    return initialAbsenceWritten&&sourceAbsent&&alien.recording;
}
const char* AuthoredAlienRequestRecording(uint32_t process,uint32_t gen,uint32_t clock){
    assert(process==GetCurrentProcessId()&&gen==generation&&clock==alienSource);
    assert(player.recording&&npc.recording&&alien.recording&&hiding.recording&&kill.recording&&!sourceHeld&&initialAbsenceWritten);
    assert(playerSource==clock&&npcSource==clock&&hidingSource==clock&&killSource==clock);
    ++authoredRequests;authored={};
    if(!std::strcmp(authoredResult,"authored_spawn_queued")){authored.matching=authored.pending=true;authored.state="queued_in_shared_recording";}
    return authoredResult;
}
void AuthoredAlienCancelRecording(uint32_t process,uint32_t gen,uint32_t clock){
    assert(process==GetCurrentProcessId()&&gen==generation&&clock==alienSource);
    // Coordinator revokes the request before stopping any recorder. No native
    // despawn/pair cancellation boundary is substituted here.
    assert(player.recording&&npc.recording&&alien.recording&&hiding.recording&&kill.recording);
    ++authoredCancels;authored.pending=authored.observing=false;
}
AuthoredAlienRecordingSnapshot AuthoredAlienRecordingRead(uint32_t process,uint32_t gen,uint32_t clock){
    assert(process==GetCurrentProcessId()&&gen==generation&&clock==alienSource);return authored;
}
void AlienChannelRecordCancel(){if(sourceHeld)++sourceCancels;if(!sourceCancel)return;sourceHeld=false;alien.recording=false;}
bool AlienChannelRecordCommit(){
    assert(sourceHeld&&player.recording&&npc.recording&&alien.recording&&hiding.recording&&kill.recording&&door.recording&&world.recording);
    assert(playerSource==npcSource&&playerSource==alienSource&&playerSource==hidingSource&&playerSource==killSource&&playerSource==doorSource&&playerSource==worldSource);
    ++sourceCommits;if(!sourceCommit)return false;sourceHeld=false;return true;
}
std::string AlienChannelJson(){return "{}";}
bool PlayerChannelRecordingSource(uint32_t& value){value=playerSource;return value!=0;}
bool NpcPositionRecordingSource(uint32_t& value){value=npcSource;return value!=0;}
bool AlienChannelRecordingSource(uint32_t& value){value=alienSource;return value!=0;}
bool HidingChannelRecordingSource(uint32_t& value){value=hidingSource;return value!=0;}
bool HidingKillChannelRecordingSource(uint32_t& value){value=killSource;return value!=0;}
bool DoorChannelRecordingSource(uint32_t& value){value=doorSource;return value!=0;}
bool WorldChannelRecordingSource(uint32_t& value){value=worldSource;return value!=0;}
const char* PlayerChannelRecordStartAt(uint32_t value){player.recording=true;playerSource=player.sourceStartMs=value;return "recording_native_input";}
const char* NpcPositionRecordStartAt(uint32_t value){npc.recording=true;npcSource=npc.sourceStartMs=value;return "recording";}
const char* AlienChannelRecordStartAt(uint32_t value){assert(sourceHeld);alien.recording=true;alienSource=value;return "recording";}
const char* HidingChannelRecordStartAt(uint32_t value){hiding.recording=true;hidingSource=value;return "recording";}
const char* HidingKillChannelRecordStartAt(uint32_t value){assert(sourceHeld);if(!killStart)return "kill_source_refused";kill.recording=true;killSource=value;return "recording";}
const char* DoorChannelRecordStartAt(uint32_t value){door={};door.recording=true;doorSource=value;return "recording";}
const char* WorldChannelRecordStartAt(uint32_t value){world={};world.recording=true;worldSource=value;return "recording";}
const char* PlayerChannelRecordStop(){player.recording=false;return "recording_stopped";}
const char* NpcPositionRecordStop(){npc.recording=false;return "recorded";}
const char* AlienChannelRecordStop(){alien.recording=false;return "recorded";}
const char* HidingChannelRecordStop(){hiding.recording=false;return "recorded";}
const char* HidingKillChannelRecordStop(){kill.recording=false;return "recorded";}
const char* DoorChannelRecordStop(){door.recording=false;return "recorded";}
const char* WorldChannelRecordStop(){world.recording=false;return "recorded";}
const char* PlayerChannelReplayPrepare(bool){++playerPrepared;player.prepared=true;player.baselineReady=player.finished=false;return "prepared_native_baseline_pending";}
const char* NpcPositionReplayPrepare(bool){++npcPrepared;npc.prepared=true;return "prepared";}
const char* AlienChannelReplayPrepare(bool){alien={};alien.prepared=true;if(alienPrepareFails){alien.failed=true;return "alien_replay_prepare_failed";}return "prepared";}
const char* HidingChannelReplayPrepare(){assert(player.baselineReady);hiding={};hiding.prepared=true;return "prepared";}
const char* HidingKillChannelReplayPrepare(){assert(player.baselineReady&&hiding.baselineReady&&alien.lifecycleReady);kill={};kill.prepared=true;return "prepared";}
const char* DoorChannelReplayPrepare(){assert(player.baselineReady);door={};door.prepared=door.baselineReady=true;return "prepared";}
const char* WorldChannelReplayPrepare(){assert(player.baselineReady);world={};world.prepared=world.baselineReady=true;return "prepared";}
const char* PlayerChannelReplayRunAt(uint32_t value){player.prepared=false;player.replaying=true;player.startedMs=value;return "replaying";}
const char* NpcPositionReplayRunAt(uint32_t value){npc.prepared=false;npc.replaying=true;npc.startedMs=value;return "replaying";}
const char* AlienChannelReplayRunAt(uint32_t){alien.prepared=false;alien.replaying=true;return "replaying";}
const char* HidingChannelReplayRunAt(uint32_t value){hiding.replaying=true;hiding.startedMs=value;return "replaying";}
const char* HidingKillChannelReplayRunAt(uint32_t value){kill.replaying=true;kill.startedMs=value;return "replaying";}
const char* DoorChannelReplayRunAt(uint32_t value){door.replaying=true;door.startedMs=value;return "replaying";}
const char* WorldChannelReplayRunAt(uint32_t value){world.replaying=true;world.startedMs=value;return "replaying";}
const char* PlayerChannelReplayStop(){cleanup.push_back('P');player.prepared=player.replaying=false;native.restartRequired=native.constructionAttempted;return "replay_stopped";}
const char* NpcPositionReplayStop(){cleanup.push_back('N');npc.prepared=npc.replaying=false;NpcPositionReplayBootstrapCancel();return "stopped";}
void AlienChannelReplayStop(){cleanup.push_back('A');alien.prepared=alien.replaying=false;}
const char* HidingChannelReplayStop(){cleanup.push_back('H');hiding.prepared=hiding.replaying=false;return "stopped";}
void HidingKillChannelReplayStop(){cleanup.push_back('K');kill.prepared=kill.replaying=false;}
const char* DoorChannelReplayStop(){cleanup.push_back('D');door.prepared=door.replaying=false;return "stopped";}
void WorldChannelReplayStop(){cleanup.push_back('W');world.prepared=world.replaying=false;}
}
int main(){
    using namespace aimp;
    const auto path=std::filesystem::current_path()/("combined-replay-test-"+std::to_string(GetCurrentProcessId()));
    assert(!std::filesystem::exists(path));std::filesystem::create_directories(path/"aimp-agent");directory=path.string();
    playerInstallAvailable=false;MultiplayerRecordStart();MultiplayerReplayLocalTick(true,false);
    assert(MultiplayerReplayRead().failed&&!player.recording&&!npc.recording&&!playerPrepared);
    assert(!std::strcmp(MultiplayerReplayRead().state,"combined_trial_native_player_consumer_unavailable"));
    assert(!sourcePrepares&&!sourceHeld);playerInstallAvailable=true;
    // Native source waiting does not choose a clock, renew its fixed lease,
    // start a partial recording, or consume the one-shot remote player.
    sourceReady=false;MultiplayerRecordStart();MultiplayerReplayLocalTick(true,false);
    assert(MultiplayerReplayRead().pending&&MultiplayerReplayRead().sourceAdmission&&!player.recording&&!sourceCommits&&!playerPrepared);
    const auto reserved=sourceReservedAt;now+=2000;MultiplayerReplayLocalTick(true,false);
    assert(sourceReservedAt==reserved&&MultiplayerReplayRead().sourceStartMs==0&&!npc.recording);
    assert(!std::strcmp(MultiplayerReplayStop(),"stopped"));assert(!sourceHeld&&sourceCancels==1);
    MultiplayerRecordStart();MultiplayerReplayLocalTick(true,false);sourceCancel=false;
    assert(!std::strcmp(MultiplayerReplayStop(),"source_cancel_failed")&&sourceHeld&&MultiplayerReplayRead().failed);
    assert(!std::strcmp(MultiplayerRecordStart(),"combined_trial_busy"));
    sourceCancel=true;assert(!std::strcmp(MultiplayerReplayStop(),"stopped")&&!sourceHeld);
    // A changed actor/fault rejects admission and rolls back the retained hold.
    MultiplayerRecordStart();MultiplayerReplayLocalTick(true,false);sourceFailure="alien_source_lifetime_changed";
    MultiplayerReplayLocalTick(true,false);assert(MultiplayerReplayRead().failed&&!sourceHeld&&!player.recording);
    sourceFailure=nullptr;sourceReady=true;killStart=false;
    MultiplayerRecordStart();MultiplayerReplayLocalTick(true,false);
    assert(MultiplayerReplayRead().failed&&!sourceHeld&&!player.recording&&!npc.recording&&!alien.recording&&!hiding.recording&&!kill.recording);
    assert(!sourceCommits&&!playerPrepared);killStart=true;sourceCommit=false;
    MultiplayerRecordStart();MultiplayerReplayLocalTick(true,false);
    assert(MultiplayerReplayRead().failed&&!sourceHeld&&!player.recording&&!npc.recording&&!alien.recording&&!hiding.recording&&!kill.recording);
    assert(sourceCommits==1&&!playerPrepared);sourceCommit=true;now=1000;
    playerInstallAvailable=true;coldInstallMs=8000;
    assert(!std::strcmp(MultiplayerRecordStart(),"queued"));MultiplayerReplayLocalTick(true,false);
    assert(player.recording&&npc.recording&&alien.recording&&hiding.recording&&kill.recording&&playerSource==npcSource&&playerSource==alienSource&&playerSource==hidingSource&&playerSource==killSource&&playerSource==now);
    assert(playerSource==9000&&MultiplayerReplayRead().elapsedMs==0); // Cold installation precedes the source clock.
    now+=5000;assert(!std::strcmp(MultiplayerRecordStop(),"recorded"));
    // All connected native consumers must exist before the one-shot player.
    headingAvailable=false;MultiplayerReplayStart();MultiplayerReplayLocalTick(true,false);
    assert(MultiplayerReplayRead().failed&&!playerPrepared&&!npcPrepared);
    assert(!std::strcmp(MultiplayerReplayRead().state,"combined_trial_native_heading_unavailable"));headingAvailable=true;
    // A bad sealed stream fails before the loader or one-shot player, and is
    // identified separately from authentic but mismatched source clocks.
    struct RejectedStream {uint32_t* clock;const char* reason;};
    for(const auto& rejected:std::initializer_list<RejectedStream>{
        {&playerSource,"combined_player_recording_invalid"},{&npcSource,"combined_npc_recording_invalid"},
        {&alienSource,"combined_alien_recording_invalid"},{&hidingSource,"combined_hiding_recording_invalid"},
        {&killSource,"combined_hiding_kill_recording_invalid"},{&doorSource,"combined_door_recording_invalid"},
        {&worldSource,"combined_world_recording_invalid"}}){
        const auto saved=*rejected.clock;*rejected.clock=0;
        MultiplayerReplayLoadCheckpoint();MultiplayerReplayLocalTick(true,false);
        assert(MultiplayerReplayRead().failed&&!playerPrepared&&!npcPrepared&&!preloadLoads&&!preloadActive);
        assert(!std::strcmp(MultiplayerReplayRead().state,rejected.reason));*rejected.clock=saved;
    }
    // Refuse unrelated fixtures before constructing the one-shot native player.
    ++npcSource;MultiplayerReplayStart();MultiplayerReplayLocalTick(true,false);
    assert(MultiplayerReplayRead().failed&&!playerPrepared&&!npcPrepared);--npcSource;
    ++hidingSource;MultiplayerReplayStart();MultiplayerReplayLocalTick(true,false);
    assert(MultiplayerReplayRead().failed&&!playerPrepared&&!npcPrepared);--hidingSource;
    ++killSource;MultiplayerReplayStart();MultiplayerReplayLocalTick(true,false);
    assert(MultiplayerReplayRead().failed&&!playerPrepared&&!npcPrepared);--killSource;
    ++doorSource;MultiplayerReplayStart();MultiplayerReplayLocalTick(true,false);
    assert(MultiplayerReplayRead().failed&&!playerPrepared&&!npcPrepared);--doorSource;
    ++worldSource;MultiplayerReplayStart();MultiplayerReplayLocalTick(true,false);
    assert(MultiplayerReplayRead().failed&&!playerPrepared&&!npcPrepared);--worldSource;
    // A clean native checkpoint generation may follow the recorded generation.
    ++generation;MultiplayerReplayStart();MultiplayerReplayLocalTick(true,false);
    assert(playerPrepared==1&&npcPrepared==1&&player.prepared&&npc.prepared);
    now+=1000;MultiplayerReplayLocalTick(false,false);assert(!player.replaying&&!npc.replaying);
    player.baselineReady=true;native.constructionAttempted=true;
    now+=20;MultiplayerReplayLocalTick(false,false);assert(!player.replaying&&!npc.replaying&&!alien.replaying);
    alien.lifecycleReady=true;
    now+=20;MultiplayerReplayLocalTick(false,false);
    assert(hiding.prepared&&!hiding.replaying&&!player.replaying);
    hiding.baselineReady=true;now+=20;MultiplayerReplayLocalTick(false,false);
    assert(player.replaying&&npc.replaying&&hiding.replaying&&kill.replaying&&player.startedMs==now&&npc.startedMs==now&&hiding.startedMs==now&&kill.startedMs==now);
    assert(door.replaying&&world.replaying&&door.startedMs==now&&world.startedMs==now);
    // Shorter player stream retains its body until NPC playback finishes.
    player.finished=true;MultiplayerReplayLocalTick(false,false);assert(cleanup.empty());
    pairedBusy=true;npcOwners=1;spawnRequested=99;
    npc.replaying=false;MultiplayerReplayLocalTick(false,false);
    assert(cleanup.empty());alien.finished=true;alien.replaying=false;alienIdle=false;
    MultiplayerReplayLocalTick(false,false);
    assert(cleanup.empty());hiding.finished=true;hiding.replaying=false;hidingIdle=false;
    MultiplayerReplayLocalTick(false,false);
    assert(cleanup.empty());kill.finished=true;kill.replaying=false;killIdle=false;
    MultiplayerReplayLocalTick(false,false);
    assert(cleanup.empty());door.finished=true;MultiplayerReplayLocalTick(false,false);
    assert(cleanup.empty());world.finished=true;worldIdle=false;MultiplayerReplayLocalTick(false,false);
    assert(cleanup==std::vector<char>({'W','D','K','H','A','N','P'})&&MultiplayerReplayRead().restartRequired);
    assert(!MultiplayerReplayRead().failed&&!MultiplayerReplayRead().replaying&&MultiplayerReplayRead().cleaning);
    now+=100;MultiplayerReplayLocalTick(false,false);assert(MultiplayerReplayRead().cleaning);
    assert(!std::strcmp(MultiplayerReplayStart(),"combined_trial_busy"));
    pairedBusy=false;npcOwners=0;MultiplayerReplayLocalTick(false,false);assert(MultiplayerReplayRead().cleaning);
    spawnRequested=0;MultiplayerReplayLocalTick(false,false);assert(MultiplayerReplayRead().cleaning);
    alienIdle=true;MultiplayerReplayLocalTick(false,false);assert(MultiplayerReplayRead().cleaning);
    hidingIdle=true;MultiplayerReplayLocalTick(false,false);assert(MultiplayerReplayRead().cleaning);
    killIdle=true;scriptsIdle=false;MultiplayerReplayLocalTick(false,false);assert(MultiplayerReplayRead().cleaning);
    scriptsIdle=true;MultiplayerReplayLocalTick(false,false);assert(MultiplayerReplayRead().cleaning);
    worldIdle=true;native.cleanupDeferredForWorld=true;MultiplayerReplayLocalTick(false,false);assert(MultiplayerReplayRead().cleaning);
    native.cleanupDeferredForWorld=false;retirement.active=true;
    MultiplayerReplayLocalTick(false,false);assert(MultiplayerReplayRead().cleaning);
    retirement.ready=true;MultiplayerReplayLocalTick(false,false);assert(MultiplayerReplayRead().cleaning);
    retirement.active=false;native.constructionAttempted=native.restartRequired=false;
    MultiplayerReplayLocalTick(false,false);assert(!MultiplayerReplayRead().cleaning&&!MultiplayerReplayRead().failed);
    // Native reuse clears construction flags, but a duplicate stop must retain
    // the real completed cleanup receipt and cannot stop any consumer twice.
    const auto completeJson=MultiplayerReplayJson();const auto completeCalls=cleanup.size();
    assert(completeJson.find("\"cleanupResult\":\"complete_native_trial_requires_evidence_review\"")!=std::string::npos);
    now+=100;assert(!std::strcmp(MultiplayerReplayStop(),"stopped"));
    assert(!std::strcmp(MultiplayerReplayStop(),"stopped"));
    assert(MultiplayerReplayJson()==completeJson&&cleanup.size()==completeCalls);
    // Stop acknowledges revocation separately from asynchronous native cleanup.
    // A stuck pair cannot authorize another trial or force a body destruction.
    native={};player={};npc={};MultiplayerReplayStart();MultiplayerReplayLocalTick(true,false);
    pairedBusy=true;native.constructionAttempted=true;spawnRequested=99;
    assert(!std::strcmp(MultiplayerReplayStop(),"stopping_native_cleanup"));
    now+=15001;MultiplayerReplayLocalTick(false,false);
    assert(MultiplayerReplayRead().cleaning&&MultiplayerReplayRead().failed&&MultiplayerReplayRead().cleanupTimedOut);
    const auto timeoutStarted=combined.cleanupStarted;const auto timeoutCalls=cleanup.size();
    assert(!std::strcmp(MultiplayerReplayStop(),"stopping_native_cleanup"));
    assert(combined.cleanupStarted==timeoutStarted&&cleanup.size()==timeoutCalls);
    assert(!std::strcmp(MultiplayerReplayStart(),"combined_trial_busy"));
    pairedBusy=false;spawnRequested=0;MultiplayerReplayLocalTick(false,false);
    assert(!MultiplayerReplayRead().cleaning&&MultiplayerReplayRead().failed);
    native={};const auto lateJson=MultiplayerReplayJson();
    assert(lateJson.find("cleanup_completed_after_timeout_restart_required")!=std::string::npos);
    assert(!std::strcmp(MultiplayerReplayStop(),"stopped"));
    assert(MultiplayerReplayJson()==lateJson&&cleanup.size()==timeoutCalls);
    // Changed identity/extra loads do not silently reuse the same recording.
    native={};player={};npc={};++generation;
    MultiplayerReplayStart();MultiplayerReplayLocalTick(true,false);assert(MultiplayerReplayRead().failed&&playerPrepared==2);
    // Admission checks actual Session networking, even if INI still says off.
    MultiplayerRecordStart();MultiplayerReplayLocalTick(true,true);assert(MultiplayerReplayRead().failed&&!player.recording);
    // The new native source option never cuts off a pre-existing action to
    // make the scene absent. Initial absence must actually be written before
    // the native request, even though all recorder start calls succeeded.
    sourceAbsent=false;MultiplayerRecordStart(true);MultiplayerReplayLocalTick(true,false);
    assert(MultiplayerReplayRead().failed&&!authoredRequests&&!player.recording);
    sourceAbsent=true;initialAbsenceWritten=false;MultiplayerRecordStart(true);MultiplayerReplayLocalTick(true,false);
    assert(MultiplayerReplayRead().failed&&!authoredRequests&&!player.recording&&!alien.recording);
    initialAbsenceWritten=true;authoredResult="authored_recording_native_context_refused";
    MultiplayerRecordStart(true);MultiplayerReplayLocalTick(true,false);
    assert(MultiplayerReplayRead().failed&&authoredRequests==1&&!authoredCancels&&!player.recording);
    authoredResult="authored_spawn_queued";MultiplayerRecordStart(true);MultiplayerReplayLocalTick(true,false);
    assert(MultiplayerReplayRead().recording&&MultiplayerReplayRead().alienSpawnQueued&&authoredRequests==2);
    now+=20;MultiplayerReplayLocalTick(false,false);assert(authoredRequests==2); // Never requeue a pending native call.
    authored.pending=false;authored.observing=authored.observed=true;authored.calls=1;authored.state="native_alien_body_observed";
    now+=20;MultiplayerReplayLocalTick(false,false);assert(MultiplayerReplayRead().alienSpawnObserved);
    assert(!std::strcmp(MultiplayerRecordStop(),"recorded")&&authoredCancels==1&&!player.recording);
    // Stop before the actual body receipt revokes the lease and refuses a
    // successful present recording; failure in the native phase does likewise.
    MultiplayerRecordStart(true);MultiplayerReplayLocalTick(true,false);
    assert(!std::strcmp(MultiplayerRecordStop(),"recording_failed")&&authoredCancels==2&&!alien.recording);
    MultiplayerRecordStart(true);MultiplayerReplayLocalTick(true,false);
    authored.pending=false;authored.failed=true;authored.state="trigger_phase_timeout";
    MultiplayerReplayLocalTick(false,false);
    assert(MultiplayerReplayRead().failed&&authoredCancels==3&&!player.recording&&!alien.recording);
    // Native reload is queued once, after sealed five-stream identity, with
    // provisional actor gates armed before the loader. It consumes no player
    // context until the same next generation has actually loaded and held8.
    native={};player={};npc={};alien={};hiding={};kill={};
    MultiplayerRecordStart();MultiplayerReplayLocalTick(true,false);
    assert(MultiplayerReplayRead().recording&&!std::strcmp(MultiplayerRecordStop(),"recorded"));
    assert(!std::strcmp(MultiplayerReplayLoadCheckpoint(),"queued"));
    MultiplayerReplayLocalTick(true,false);
    assert(MultiplayerReplayRead().reloading&&preloadActive&&preloadLoads==1);
    const auto beforePrepared=playerPrepared;
    MultiplayerReplayLocalTick(false,false);assert(preloadLoads==1&&playerPrepared==beforePrepared);
    ++generation;preloadHeld=true;preloadWorldReady=false;now+=20000;MultiplayerReplayLocalTick(false,false);
    assert(MultiplayerReplayRead().reloading&&!MultiplayerReplayRead().failed&&!preloadReceipt&&playerPrepared==beforePrepared);
    preloadWorldReady=true;MultiplayerReplayLocalTick(false,false);const auto firstReadyAt=preloadReadyAt;
    assert(!MultiplayerReplayRead().reloading&&MultiplayerReplayRead().loadReady&&preloadActive&&!MultiplayerReplayRead().failed);
    ++now;MultiplayerReplayLocalTick(false,false);assert(preloadReceipt&&preloadReadyAt==firstReadyAt);
    assert(!std::strcmp(MultiplayerRecordStart(),"combined_trial_busy"));
    assert(!std::strcmp(MultiplayerReplayStart(),"queued"));MultiplayerReplayLocalTick(true,false);
    assert(MultiplayerReplayRead().preparing&&playerPrepared==beforePrepared+1);
    MultiplayerReplayStop();MultiplayerReplayLocalTick(false,false);
    assert(!preloadActive&&!MultiplayerReplayRead().cleaning);
    // A held reservation remains coordinated between commands. A real peer
    // arriving there retires only that preload and cannot inherit its owners.
    native={};player={};npc={};alien={};hiding={};kill={};preloadLoads=0;
    MultiplayerRecordStart();MultiplayerReplayLocalTick(true,false);
    assert(!std::strcmp(MultiplayerRecordStop(),"recorded"));
    MultiplayerReplayLoadCheckpoint();MultiplayerReplayLocalTick(true,false);
    ++generation;preloadHeld=true;MultiplayerReplayLocalTick(false,false);
    assert(MultiplayerReplayRead().loadReady);
    MultiplayerReplayLocalTick(false,true);
    assert(MultiplayerReplayRead().failed&&!MultiplayerReplayRead().loadReady&&!preloadActive);
    MultiplayerReplayLocalTick(false,false);
    assert(!MultiplayerReplayRead().cleaning);
    // A native preparation can reserve its lifetime and then reject the first
    // lifecycle packet. Roll that reservation back before consuming a player.
    native={};player={};npc={};alien={};hiding={};kill={};door={};world={};
    MultiplayerRecordStart();MultiplayerReplayLocalTick(true,false);
    assert(!std::strcmp(MultiplayerRecordStop(),"recorded"));
    const auto untouchedPlayer=playerPrepared;alienPrepareFails=true;cleanup.clear();
    MultiplayerReplayStart();MultiplayerReplayLocalTick(true,false);
    assert(MultiplayerReplayRead().failed&&MultiplayerReplayRead().cleaning&&!alien.prepared&&!npc.prepared);
    assert(playerPrepared==untouchedPlayer&&cleanup==std::vector<char>({'A','N'}));
    MultiplayerReplayLocalTick(false,false);assert(!MultiplayerReplayRead().cleaning);
    alienPrepareFails=false;MultiplayerReplayStart();MultiplayerReplayLocalTick(true,false);
    assert(MultiplayerReplayRead().preparing&&playerPrepared==untouchedPlayer+1);
    MultiplayerReplayStop();MultiplayerReplayLocalTick(false,false);assert(!MultiplayerReplayRead().cleaning);
    // A new operation resets the receipt latch. Its actual native failure and
    // asynchronous cleanup then survive repeated stops after context reuse.
    native={};player={};npc={};alien={};hiding={};kill={};door={};world={};cleanup.clear();
    assert(!std::strcmp(MultiplayerReplayStart(),"queued"));MultiplayerReplayLocalTick(true,false);
    assert(MultiplayerReplayRead().preparing);native.constructionAttempted=true;alien.failed=true;alien.reason="exact_alien_native_failure";npcOwners=1;
    MultiplayerReplayLocalTick(false,false);
    assert(MultiplayerReplayRead().failed&&MultiplayerReplayRead().cleaning);
    assert(cleanup==std::vector<char>({'A','N','P'}));
    native={};npcOwners=0;retirement.active=retirement.failed=true;
    MultiplayerReplayLocalTick(false,false);
    assert(!MultiplayerReplayRead().cleaning&&!std::strcmp(MultiplayerReplayRead().state,"exact_alien_native_failure"));
    assert(MultiplayerReplayRead().firstFailure.reason=="exact_alien_native_failure");
    const auto failedJson=MultiplayerReplayJson();const auto failedCalls=cleanup.size();
    assert(!std::strcmp(MultiplayerReplayStop(),"stopped"));
    assert(!std::strcmp(MultiplayerReplayStop(),"stopped"));
    assert(MultiplayerReplayJson()==failedJson&&cleanup.size()==failedCalls&&retirement.failed&&MultiplayerReplayRead().failed);
    // Real coordinator reservation uses the already-primed NPC load key. The
    // boundary doubles below do not grant construction or stand in for native
    // catalog closure, which is covered by the actual catalog fixture.
    auto prepareCatalogRecording=[&](){
        combined={};native={};player={};npc={};alien={};hiding={};kill={};door={};world={};retirement={};cleanup.clear();
        pairedBusy=false;npcOwners=spawnRequested=0;preloadActive=preloadHeld=preloadFailed=preloadCommitted=preloadReceipt=false;preloadLoads=0;preloadWorldReady=true;
        sourceHeld=false;sourceReady=sourceCommit=sourceCancel=true;sourceFailure=nullptr;alienPrepareFails=false;
        alienIdle=hidingIdle=killIdle=doorIdle=worldIdle=scriptsIdle=preloadCancelAllowed=true;
        catalogAllowed=catalogCommitAllowed=catalogFinish=catalogRoots=bootstrapKeyAvailable=true;catalogCommitted=false;
        catalogReserves=catalogCommits=catalogFinishes=catalogCancels=0;catalogKey={};bootstrapKey={};now+=100;
        npcLocalActors=8;recordedLoadAllowed=recordedLoadFinished=recordedLoadReady=true;recordedArms=0;
        retirement.ready=true;retirement.consumedSerial=retirement.receipt.serial=91;retirement.receipt.owner.generation=generation;
        assert(!std::strcmp(MultiplayerRecordStart(),"queued"));MultiplayerReplayLocalTick(true,false);
        assert(MultiplayerReplayRead().recording&&!std::strcmp(MultiplayerRecordStop(),"recorded"));
    };
    prepareCatalogRecording();npcLocalActors=7;
    MultiplayerReplayStart();MultiplayerReplayLocalTick(true,false);
    assert(MultiplayerReplayRead().failed&&!recordedArms&&!preloadLoads);
    MultiplayerReplayLoadCheckpoint();MultiplayerReplayLocalTick(true,false);
    assert(MultiplayerReplayRead().reloading&&recordedArms==1&&preloadLoads==1);
    ++generation;npcLocalActors=8;preloadHeld=true;recordedLoadFinished=false;
    MultiplayerReplayLocalTick(false,false);
    assert(MultiplayerReplayRead().failed&&!catalogFinishes&&MultiplayerReplayRead().firstFailure.reason=="combined_recorded_checkpoint_native_read_unproved");
    MultiplayerReplayLocalTick(false,false);
    prepareCatalogRecording();recordedLoadAllowed=false;MultiplayerReplayLoadCheckpoint();MultiplayerReplayLocalTick(true,false);
    assert(MultiplayerReplayRead().failed&&!preloadLoads&&recordedArms==1);MultiplayerReplayLocalTick(false,false);
    prepareCatalogRecording();recordedLoadReady=false;const auto untouched=playerPrepared;
    MultiplayerReplayStart();MultiplayerReplayLocalTick(true,false);
    assert(MultiplayerReplayRead().failed&&playerPrepared==untouched&&!std::strcmp(MultiplayerReplayRead().state,"combined_recorded_checkpoint_reload_required"));
    for(unsigned refused=0;refused<4;++refused){prepareCatalogRecording();
        if(refused==0)bootstrapKeyAvailable=false;if(refused==1)catalogRoots=false;
        if(refused==2)catalogAllowed=false;if(refused==3)catalogCommitAllowed=false;
        const auto previous=playerPrepared;MultiplayerReplayLoadCheckpoint();MultiplayerReplayLocalTick(true,false);
        assert(MultiplayerReplayRead().failed&&!preloadLoads&&playerPrepared==previous&&!preloadActive);
        assert(catalogCancels==(refused==3?1u:0u));MultiplayerReplayLocalTick(false,false);
        assert(!MultiplayerReplayRead().cleaning);
    }
    prepareCatalogRecording();const auto unconstructed=playerPrepared;
    MultiplayerReplayLoadCheckpoint();MultiplayerReplayLocalTick(true,false);
    assert(preloadLoads==1&&catalogReserves==1&&catalogCommits==1&&catalogCommitted&&!catalogFinishes);
    MultiplayerReplayLocalTick(false,false);assert(preloadLoads==1&&playerPrepared==unconstructed);
    ++generation;preloadHeld=true;catalogFinish=false;MultiplayerReplayLocalTick(false,false);
    assert(MultiplayerReplayRead().reloading&&!MultiplayerReplayRead().loadReady&&catalogFinishes==1);
    catalogFinish=true;MultiplayerReplayLocalTick(false,false);
    assert(MultiplayerReplayRead().loadReady&&catalogFinishes==2&&playerPrepared==unconstructed);
    assert(!std::strcmp(MultiplayerReplayStart(),"queued"));MultiplayerReplayLocalTick(true,false);
    assert(playerPrepared==unconstructed+1&&MultiplayerReplayRead().preparing);
    MultiplayerReplayStop();MultiplayerReplayLocalTick(false,false);assert(!catalogCancels&&!MultiplayerReplayRead().cleaning);
    prepareCatalogRecording();MultiplayerReplayLoadCheckpoint();MultiplayerReplayLocalTick(true,false);
    MultiplayerReplayStop();MultiplayerReplayLocalTick(false,false);
    assert(catalogCommitted&&!catalogCancels&&preloadLoads==1); // Native commit is never refunded by Stop.
    prepareCatalogRecording();MultiplayerReplayLoadCheckpoint();MultiplayerReplayLocalTick(true,false);
    generation+=2;preloadHeld=true;MultiplayerReplayLocalTick(false,false);
    assert(MultiplayerReplayRead().failed&&!catalogFinishes&&!catalogCancels); // Replacement generation cannot finish.
    // Encounter placement still commits and proves the real catalog reload.
    // Only after that receipt may it release provisional NPC/script owners.
    prepareCatalogRecording();const auto roomUnconstructed=playerPrepared;
    MultiplayerReplayLoadCheckpoint(true);MultiplayerReplayLocalTick(true,false);
    assert(preloadLoads==1&&catalogCommitted&&preloadActive);
    ++generation;preloadHeld=true;catalogFinish=false;MultiplayerReplayLocalTick(false,false);
    assert(MultiplayerReplayRead().reloading&&preloadActive&&!MultiplayerReplayRead().roomPlacementReady);
    catalogFinish=true;MultiplayerReplayLocalTick(false,false);
    assert(MultiplayerReplayRead().roomPlacementReady&&!MultiplayerReplayRead().loadReady&&!preloadActive);
    assert(!MultiplayerReplayRead().reloading&&playerPrepared==roomUnconstructed&&!catalogCancels);
    assert(MultiplayerReplayJson().find("\"roomPlacementReady\":true")!=std::string::npos);
    // No held-NPC lease is claimed while the original bounded placement runs.
    now+=16000;MultiplayerReplayLocalTick(true,false);
    assert(MultiplayerReplayRead().roomPlacementReady&&!MultiplayerReplayRead().failed&&!preloadActive);
    assert(!std::strcmp(MultiplayerReplayStart(),"queued"));MultiplayerReplayLocalTick(true,false);
    assert(MultiplayerReplayRead().preparing&&playerPrepared==roomUnconstructed+1);
    MultiplayerReplayStop();MultiplayerReplayLocalTick(false,false);
    for(unsigned refusal=0;refusal<2;++refusal){
        prepareCatalogRecording();MultiplayerReplayLoadCheckpoint(true);MultiplayerReplayLocalTick(true,false);
        ++generation;preloadHeld=true;
        if(refusal==0)preloadCancelAllowed=false;else scriptsIdle=false;
        const auto prior=playerPrepared;MultiplayerReplayLocalTick(false,false);
        assert(MultiplayerReplayRead().failed&&!MultiplayerReplayRead().roomPlacementReady&&playerPrepared==prior);
        assert(!std::strcmp(MultiplayerReplayRead().firstFailure.reason.c_str(),"combined_room_load_gate_retirement_failed"));
        preloadCancelAllowed=scriptsIdle=true;NpcPositionReplayBootstrapCancel();MultiplayerReplayLocalTick(false,false);
    }
    // A component can stop itself before the coordinator sees its error.
    // Preserve that original source failure, not the default cleanup "stopped",
    // and never publish a shared identity seal for the partial recording.
    prepareCatalogRecording();
    std::ifstream sealBeforeFile(path/"aimp-agent"/"multiplayer-recording.identity",std::ios::binary);
    const std::string sealBefore((std::istreambuf_iterator<char>(sealBeforeFile)),{});sealBeforeFile.close();
    ++now;assert(!std::strcmp(MultiplayerRecordStart(),"queued"));MultiplayerReplayLocalTick(true,false);
    const auto failedSource=MultiplayerReplayRead().sourceStartMs;
    now+=61125;npc.recording=false;npc.failed=true;npc.reason="recording_actor_binding_changed";
    MultiplayerReplayLocalTick(false,false);const auto failure=MultiplayerReplayRead().firstFailure;
    assert(failure.retained&&failure.recording&&failure.atMs==now&&failure.process==GetCurrentProcessId()&&
        failure.generation==generation&&failure.sourceStartMs==failedSource&&failure.component=="npc"&&failure.reason==npc.reason);
    assert(MultiplayerReplayRead().failed&&!player.recording&&!alien.recording&&!hiding.recording&&!kill.recording&&!door.recording&&!world.recording);
    assert(combined.cleanupResult=="recording_actor_binding_changed"&&!player.terminalRecorded);
    const auto failedSourceJson=MultiplayerReplayJson();npc.reason="later_component_cleanup";
    MultiplayerReplayStop();MultiplayerReplayStop();assert(MultiplayerReplayJson()==failedSourceJson);
    std::ifstream sealAfterFile(path/"aimp-agent"/"multiplayer-recording.identity",std::ios::binary);
    const std::string sealAfter((std::istreambuf_iterator<char>(sealAfterFile)),{});sealAfterFile.close();assert(sealAfter==sealBefore);
    // A genuine terminal-health producer receipt remains distinct. All stream
    // action journals must drain before the existing seal operation succeeds.
    prepareCatalogRecording();++now;MultiplayerRecordStart();MultiplayerReplayLocalTick(true,false);
    player.terminalRecorded=true;player.terminalRecordedAt=now;pairedBusy=true;
    MultiplayerReplayLocalTick(false,false);
    assert(MultiplayerReplayRead().recording&&!MultiplayerReplayRead().firstFailure.retained&&
        !std::strcmp(MultiplayerReplayRead().state,"recording_terminal_native_drain"));
    pairedBusy=false;++now;MultiplayerReplayLocalTick(false,false);
    assert(!MultiplayerReplayRead().recording&&!MultiplayerReplayRead().failed&&!MultiplayerReplayRead().firstFailure.retained&&
        !std::strcmp(MultiplayerReplayRead().state,"recorded_shared_source_clock"));
    std::filesystem::remove(path/"aimp-agent"/"multiplayer-recording.identity");
    std::filesystem::remove(path/"aimp-agent");std::filesystem::remove(path);
    std::puts("combined replay: shared recording clock, pre-construction identity guard, native baseline barrier, exact one-load recovery and ordered cleanup PASS (native boundaries doubled)");
}
