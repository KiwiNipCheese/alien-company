// Test-only lethal outcome (NativePlayerHealthDebugKill, core/relaunch.cpp
// kill-player:<local|remote>): production queue, identity and native-phase
// adapter with an explicit native-commit double, as in test_native_health_sync.
// Not execution of retail code: the twin scenario `death` covers the game.
#include <windows.h>
DWORD KillTestTick();
#define GetTickCount KillTestTick
#include "../src/game/native_health_sync.cpp"
#include "full_player_heal_test_stubs.h"
#include <cassert>
#include <cstdio>
namespace {
alignas(16) unsigned char testBodies[2][0x5000]{},deathControls[2][80]{};
alignas(16) unsigned char testImage[0x135467C]{};
alignas(16) unsigned char testProfiles[2][64]{};
uint32_t testGeneration=7,testTick=1000;unsigned commits=0,lastHealth=99;uintptr_t testCause=0;bool testKeeps=false;bool contextValid=true,refuseDeath=false,criticalInitialized=false;
aimp::FullPlayerNativeContext context;
aimp::FullPlayerRemoteSnapshot admission;
uintptr_t P(void* p){return reinterpret_cast<uintptr_t>(p);}
void W(uintptr_t at,uint32_t value){std::memcpy(reinterpret_cast<void*>(at),&value,4);}
void __fastcall CommitDouble(void* self,void*,uint32_t health,uintptr_t cause){
    assert(!cause||cause==testCause);const auto component=P(self),body=aimp::Word(component+0x24);assert(component==body+0x320);
    const auto* section=reinterpret_cast<CRITICAL_SECTION*>(aimp::image+0x134EF48);
    assert(P(section->OwningThread)==GetCurrentThreadId()&&section->RecursionCount>0);   // native actor phase only
    assert(!aimp::NativeHealthSyncSuppress(component));++commits;lastHealth=health;
    W(component+0x1C,(100u<<16)|health);
    if(!health&&!cause){        // the ones of our own; a blow of the game has its own request
        const auto index=body==context.body?0:1;const auto control=P(deathControls[index]),request=control+12;
        W(control,uint32_t(aimp::image+0xEC23C0));W(control+4,2);W(request,uint32_t(aimp::image+0xEB19DC));
        W(request+12,refuseDeath?4:1);W(request+16,10);W(request+20,uint32_t(body+0x2CD0));W(body+0x2FF4,uint32_t(request));
        assert(aimp::NativeHealthSyncPermitsDeath(body,request));   // the native death request is ours to admit
    }
}
alignas(16) unsigned char worldBlock[16]{},managerBlock[0x90]{},playerArray[4]{};
void Setup(){
    aimp::NativePlayerHealthClear();aimp::NativeHealthSyncReset();aimp::debugKill={};aimp::seed={};
    std::memset(testBodies,0,sizeof(testBodies));std::memset(deathControls,0,sizeof(deathControls));
    aimp::image=P(testImage);aimp::installed=true;aimp::original=reinterpret_cast<aimp::Commit>(&CommitDouble);
    if(!criticalInitialized){InitializeCriticalSection(reinterpret_cast<CRITICAL_SECTION*>(aimp::image+0x134EF48));criticalInitialized=true;}
    W(aimp::image+0x134EF40,uint32_t(P(testImage)));
    testGeneration=7;testTick=1000;commits=0;lastHealth=99;contextValid=true;refuseDeath=false;
    context={aimp::image,P(testBodies[0]),P(testBodies[1]),0,7,10,1};   // body = copy of the client, local = host player
    admission={};admission.peerId=77;admission.epoch=88;admission.generation=7;admission.actorId=10;
    admission.active=admission.bound=admission.baseline=true;admission.verified=1;
    for(unsigned i=0;i<2;++i){const auto body=P(testBodies[i]);W(body,uint32_t(aimp::image+0xEF5D80));
        W(body+0x50,i?1:10);W(body+0x54,20+i);W(body+0x58,30+i);W(body+0x7C8,40+i);
        W(body+0x64,uint32_t(P(testProfiles[i])));
        W(body+0x344,uint32_t(body));W(body+0x33C,(100u<<16)|100);W(body+0x2CD0,uint32_t(body));}
    // The native local player (npc_position_native::NativePlayer: world+8 manager, +80 array, +84 count).
    W(aimp::image+0x12F0C88,uint32_t(P(worldBlock)));W(P(worldBlock)+8,uint32_t(P(managerBlock)));
    W(P(managerBlock)+0x84,1);W(P(managerBlock)+0x80,uint32_t(P(playerArray)));W(P(playerArray),uint32_t(context.local));
}
uint32_t Hp(uintptr_t body){return aimp::Word(body+0x33C)&65535;}

void KillRemoteInItsOwnPhase(){Setup();
    assert(!std::strcmp(aimp::NativePlayerHealthDebugKill(true),"queued"));
    assert(!std::strcmp(aimp::NativePlayerDebugKillRead().state,"queued_for_native_phase")&&aimp::NativePlayerDebugKillRead().queued);
    assert(!std::strcmp(aimp::NativePlayerHealthDebugKill(true),"kill_already_queued"));
    aimp::NativeHealthSyncActorPhase(context.local);assert(!commits&&Hp(context.body)==100);   // another body's phase
    aimp::NativeHealthSyncActorPhase(context.body);
    const auto s=aimp::NativePlayerDebugKillRead();
    assert(commits==1&&lastHealth==0&&Hp(context.body)==0&&Hp(context.local)==100);
    assert(!s.queued&&s.remote&&s.id==10&&!std::strcmp(s.state,"killed_native_death_requested"));
    aimp::NativeHealthSyncActorPhase(context.body);assert(commits==1);   // exactly once
    assert(!std::strcmp(aimp::NativePlayerHealthDebugKill(true),"player_already_dead"));
}
void KillLocal(){Setup();
    assert(!std::strcmp(aimp::NativePlayerHealthDebugKill(false),"queued"));
    aimp::NativeHealthSyncActorPhase(context.local);
    const auto s=aimp::NativePlayerDebugKillRead();
    assert(commits==1&&Hp(context.local)==0&&Hp(context.body)==100&&!s.remote&&s.id==1);
    assert(!std::strcmp(s.state,"killed_native_death_requested"));
    Setup();refuseDeath=true;assert(!std::strcmp(aimp::NativePlayerHealthDebugKill(false),"queued"));
    aimp::NativeHealthSyncActorPhase(context.local);
    assert(!std::strcmp(aimp::NativePlayerDebugKillRead().state,"killed_without_death_request"));
}
void Refusals(){Setup();
    contextValid=false;assert(!std::strcmp(aimp::NativePlayerHealthDebugKill(true),"no_native_player_pair"));
    Setup();W(context.body+0x50,11);assert(!std::strcmp(aimp::NativePlayerHealthDebugKill(true),"player_body_unverified"));
    Setup();aimp::installed=false;assert(!std::strcmp(aimp::NativePlayerHealthDebugKill(true),"native_health_sync_unavailable"));
    // The target changes between queueing and its phase: nothing is committed.
    Setup();assert(!std::strcmp(aimp::NativePlayerHealthDebugKill(true),"queued"));++testGeneration;
    aimp::NativeHealthSyncActorPhase(context.body);
    assert(!commits&&!std::strcmp(aimp::NativePlayerDebugKillRead().state,"kill_target_changed"));
    // A phase that never came in time does not fire late.
    Setup();assert(!std::strcmp(aimp::NativePlayerHealthDebugKill(true),"queued"));
    testTick+=aimp::session_timeouts::kNativeApplicationMs+1;aimp::NativeHealthSyncActorPhase(context.body);
    assert(!commits&&!std::strcmp(aimp::NativePlayerDebugKillRead().state,"kill_native_phase_timeout"));
    // No native manager: the phase cannot run, the kill stays queued.
    Setup();assert(!std::strcmp(aimp::NativePlayerHealthDebugKill(true),"queued"));W(aimp::image+0x134EF40,0);
    aimp::NativeHealthSyncActorPhase(context.body);assert(!commits&&aimp::NativePlayerDebugKillRead().queued);
}
// Host: the client's own HP replaces the copy's construction default, once, in
// the copy's own phase (player_channel.cpp SendHealth, before lane 1's first outcome).
void SeedCopyInItsOwnPhase(){Setup();
    assert(!std::strcmp(aimp::NativePlayerHealthSeedCopy(60,100),"queued"));
    assert(aimp::NativePlayerHealthSeedRead().queued&&!std::strcmp(aimp::NativePlayerHealthSeedCopy(60,100),"seed_already_queued"));
    aimp::NativeHealthSyncActorPhase(context.local);assert(!commits&&Hp(context.body)==100);   // another body's phase
    aimp::NativeHealthSyncActorPhase(context.body);
    const auto s=aimp::NativePlayerHealthSeedRead();
    assert(commits==1&&lastHealth==60&&Hp(context.body)==60&&Hp(context.local)==100);
    assert(!s.queued&&s.applied&&!s.failed&&s.before==100&&s.after==60&&s.id==10&&!std::strcmp(s.state,"seeded_native_commit"));
    aimp::NativeHealthSyncActorPhase(context.body);assert(commits==1);   // exactly once
    // Already at the client's value: resolved without a native call.
    Setup();W(context.body+0x33C,(100u<<16)|60);assert(!std::strcmp(aimp::NativePlayerHealthSeedCopy(60,100),"queued"));
    aimp::NativeHealthSyncActorPhase(context.body);
    assert(!commits&&aimp::NativePlayerHealthSeedRead().applied&&!std::strcmp(aimp::NativePlayerHealthSeedRead().state,"seed_copy_already_equal"));
}
void SeedRefusals(){Setup();
    assert(!std::strcmp(aimp::NativePlayerHealthSeedCopy(0,100),"seed_above_copy_maximum"));
    assert(!std::strcmp(aimp::NativePlayerHealthSeedCopy(60,90),"seed_above_copy_maximum"));   // another maximum
    assert(!std::strcmp(aimp::NativePlayerHealthSeedCopy(101,100),"seed_above_copy_maximum"));
    contextValid=false;assert(!std::strcmp(aimp::NativePlayerHealthSeedCopy(60,100),"seed_no_native_copy"));
    Setup();W(context.body+0x33C,100u<<16);assert(!std::strcmp(aimp::NativePlayerHealthSeedCopy(60,100),"seed_copy_dead"));
    Setup();aimp::installed=false;assert(!std::strcmp(aimp::NativePlayerHealthSeedCopy(60,100),"native_health_sync_unavailable"));
    // The copy changes between queueing and its phase: nothing is committed.
    Setup();assert(!std::strcmp(aimp::NativePlayerHealthSeedCopy(60,100),"queued"));W(context.body+0x58,99);
    aimp::NativeHealthSyncActorPhase(context.body);const auto changed=aimp::NativePlayerHealthSeedRead();
    assert(!commits&&changed.failed&&!changed.applied&&!std::strcmp(changed.state,"seed_copy_identity_changed"));
    // A phase that never came in time does not fire late; Clear drops a queued seed.
    Setup();assert(!std::strcmp(aimp::NativePlayerHealthSeedCopy(60,100),"queued"));
    testTick+=aimp::session_timeouts::kNativeApplicationMs+1;aimp::NativeHealthSyncActorPhase(context.body);
    assert(!commits&&!std::strcmp(aimp::NativePlayerHealthSeedRead().state,"seed_native_phase_timeout"));
    Setup();assert(!std::strcmp(aimp::NativePlayerHealthSeedCopy(60,100),"queued"));aimp::NativePlayerHealthSeedClear();
    aimp::NativeHealthSyncActorPhase(context.body);assert(!commits&&!aimp::NativePlayerHealthSeedRead().queued);
}
// A deadly blow through the hook: one the gate keeps back ([net] grab_counts_when_shown) costs nothing, by its attacker only; let through it kills.
void GrabOutcomeWaits(){Setup();
    aimp::grab_gate::keeps=+[](uintptr_t victim,uintptr_t by){return testKeeps&&victim==context.body&&by==testCause;};
    testCause=0x7777;testKeeps=true;auto* section=reinterpret_cast<CRITICAL_SECTION*>(aimp::image+0x134EF48);EnterCriticalSection(section);
    auto* component=reinterpret_cast<void*>(context.body+0x320);W(context.body+0x344,uint32_t(context.body));
    aimp::Health(component,nullptr,0,testCause);assert(commits==1&&lastHealth==100&&Hp(context.body)==100);
    aimp::Health(component,nullptr,40,testCause);assert(Hp(context.body)==40);      // an ordinary blow of the same attacker
    aimp::Health(component,nullptr,0,testCause);assert(Hp(context.body)==40);
    testKeeps=false;aimp::Health(component,nullptr,0,testCause);assert(Hp(context.body)==0);
    LeaveCriticalSection(section);aimp::grab_gate::keeps=nullptr;testCause=0;
}
// Twin [twin] start_health: this process's own player, no copy needed (load barrier).
void StartHealthOnTheLocalPlayer(){Setup();contextValid=false;
    assert(!std::strcmp(aimp::NativePlayerHealthDebugSet(0),"set_outside_living_range"));
    assert(!std::strcmp(aimp::NativePlayerHealthDebugSet(101),"set_outside_living_range"));
    assert(!std::strcmp(aimp::NativePlayerHealthDebugSet(45),"queued"));
    aimp::NativeHealthSyncActorPhase(context.local);
    const auto s=aimp::NativePlayerDebugKillRead();
    assert(commits==1&&lastHealth==45&&Hp(context.local)==45&&Hp(context.body)==100&&!s.queued&&!s.remote&&s.desired==45);
    assert(!std::strcmp(s.state,"set_native_commit"));
    // The kill keeps its own meaning (desired 0).
    Setup();assert(!std::strcmp(aimp::NativePlayerHealthDebugKill(false),"queued")&&!aimp::NativePlayerDebugKillRead().desired);
}
}
DWORD KillTestTick(){return testTick;}
namespace aimp {
uint32_t CharacterSpawnGeneration(){return testGeneration;}
bool CheckpointWorldReady(uint32_t){return false;}
bool FullPlayerCopyContext(FullPlayerNativeContext& out,bool){out=context;return contextValid;}
FullPlayerRemoteSnapshot FullPlayerRemoteGetSnapshot(){return admission;}
bool FullPlayerDamageInstall(uintptr_t){return true;}
bool AlienReplicaOwnerOwns(uintptr_t){return false;}
bool AlienReplicaOwnerIdentity(const AlienReplicaOwnerBinding&,bool){return false;}
bool AlienReplicaOwnerMatches(const AlienReplicaOwnerBinding&){return false;}
bool AlienReplicaOwnerCapture(NpcPositionActor&){return false;}
void NpcPairedNativeSourceDeath(uintptr_t,uint32_t,uint32_t){}
bool NpcPairedNativeVictimBeginPending(uintptr_t){return false;}
bool HookFunction(void*,void*,void**){return false;}
void LogWrite(const char*,const char*,...){}
}
int main(){KillRemoteInItsOwnPhase();KillLocal();Refusals();SeedCopyInItsOwnPhase();SeedRefusals();StartHealthOnTheLocalPlayer();GrabOutcomeWaits();
    DeleteCriticalSection(reinterpret_cast<CRITICAL_SECTION*>(aimp::image+0x134EF48));
    std::puts("native_health_kill: queued test kill commits HP0 once in the exact body's native phase, death request, refusals; "
              "client HP seed of the host copy and twin start HP, once each in their own body's phase, refusals PASS");}
