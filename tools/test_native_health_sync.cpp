// Production queue/authority/lifetime adapter with an explicit native-commit
// double. This is not execution of retail code or native game acceptance.
#include "game/npc_position_roster.h"
#include <windows.h>
DWORD HealthTestTick();
#define GetTickCount HealthTestTick
#include "../src/game/native_health_sync.cpp"
#include "game/authored_alien_policy.h"
#include "full_player_heal_test_stubs.h"
#include <cassert>
#include <cstdio>
namespace {
alignas(16) unsigned char testBodies[2][0x5000]{},deathControls[2][80]{};
alignas(16) unsigned char testImage[0x135467C]{};
alignas(16) unsigned char testWorld[16]{},testManager[0x88]{},testPlayerArray[4]{},testProfiles[2][64]{};
alignas(16) unsigned char testNodes[6][64]{},testRefs[6][16]{},testBindOwner[4]{},testBindContainer[16]{},testBindPair[8]{};
alignas(16) unsigned char testChildren[16]{},testChildArray[4]{},testWrapper[32]{},testPhysical[0x130]{},testExecutor[32]{};
uint32_t testGeneration=7;unsigned commits=0;bool contextValid=true,refuseDeath=false;
uint32_t testTick=1000;bool checkpointReady=false,replaceDuringReady=false;unsigned readinessChecks=0;
bool criticalInitialized=false;
aimp::FullPlayerNativeContext context;
aimp::FullPlayerRemoteSnapshot admission;
aimp::NpcPositionActor capturedAlien;bool alienCapture=false;
uint32_t alienEntry=0;
uintptr_t victimPending=0;   // NpcPairedNativeVictimBeginPending double
uintptr_t P(void* p){return reinterpret_cast<uintptr_t>(p);}
void W(uintptr_t at,uint32_t value){std::memcpy(reinterpret_cast<void*>(at),&value,4);}
uintptr_t InstallDeathRequest(uintptr_t body,bool refused=false){
    const auto index=body==context.body?0:1;const auto control=P(deathControls[index]),request=control+12;
    W(control,uint32_t(aimp::image+0xEC23C0));W(control+4,2);W(request,uint32_t(aimp::image+0xEB19DC));
    W(request+12,refused?4:1);W(request+16,10);W(request+20,uint32_t(body+0x2CD0));W(body+0x2FF4,uint32_t(request));
    return request;
}
void __fastcall CommitDouble(void* self,void*,uint32_t health,uintptr_t cause){
    assert(!cause);const auto component=P(self),body=aimp::Word(component+0x24);assert(component==body+0x320);
    const auto* section=reinterpret_cast<CRITICAL_SECTION*>(aimp::image+0x134EF48);
    assert(P(section->OwningThread)==GetCurrentThreadId()&&section->RecursionCount>0);
    assert(!aimp::NativeHealthSyncSuppress(component));++commits;
    W(component+0x1C,(100u<<16)|health);
    if(!health){const auto request=InstallDeathRequest(body,refuseDeath);
        assert(aimp::NativeHealthSyncPermitsDeath(body,request));
        assert(!aimp::NativeHealthSyncPermitsDeath(body,request+4));
    }
}
void Setup(){
    aimp::NativePlayerHealthBootstrapClear();aimp::NativePlayerHealthClear();aimp::NativeHealthSyncReset();
    std::memset(testBodies,0,sizeof(testBodies));std::memset(deathControls,0,sizeof(deathControls));
    aimp::image=P(testImage);aimp::installed=true;aimp::original=reinterpret_cast<aimp::Commit>(&CommitDouble);
    if(!criticalInitialized){InitializeCriticalSection(reinterpret_cast<CRITICAL_SECTION*>(aimp::image+0x134EF48));criticalInitialized=true;}
    W(aimp::image+0x134EF40,uint32_t(P(testImage)));
    testGeneration=7;testTick=1000;commits=0;contextValid=true;refuseDeath=false;alienCapture=false;capturedAlien={};alienEntry=0;victimPending=0;
    checkpointReady=replaceDuringReady=false;readinessChecks=0;aimp::bootstrapLastFailure={};
    context={aimp::image,P(testBodies[0]),P(testBodies[1]),0,7,10,1};
    for(unsigned i=0;i<18;++i)W(aimp::image+0x1307A48+i*0xB0,0);
    W(aimp::image+0x12F0C88,uint32_t(P(testWorld)));W(P(testWorld)+8,uint32_t(P(testManager)));
    W(P(testManager)+0x84,1);W(P(testManager)+0x80,uint32_t(P(testPlayerArray)));W(P(testPlayerArray),uint32_t(context.local));
    admission={};admission.peerId=77;admission.epoch=88;admission.generation=7;admission.actorId=10;
    admission.active=admission.bound=admission.baseline=true;admission.verified=1;
    for(unsigned i=0;i<2;++i){const auto body=P(testBodies[i]);W(body,uint32_t(aimp::image+0xEF5D80));
        W(body+0x50,i?1:10);W(body+0x54,20+i);W(body+0x58,30+i);W(body+0x7C8,40+i);
        W(body+0x64,uint32_t(P(testProfiles[i])));
        W(body+0x344,uint32_t(body));W(body+0x33C,(100u<<16)|100);W(body+0x2CD0,uint32_t(body));}
}
aimp::NpcPositionActor SetupAndroid(){Setup();
    // Actual rooted Android resolver/identity policy, backed by local native
    // layout storage. Only the final commit is doubled; the health adapter's
    // production Submit/Fresh/readback path remains intact.
    const auto& authored=aimp::npc_position_native::Roster()[12];
    W(context.body+0x54,authored.leaf);W(context.body+0x58,authored.parent);W(P(testProfiles[0])+4,2);
    const auto entry=aimp::image+0x1307A48;
    W(entry,uint32_t(context.body));W(entry+12,uint32_t(P(testWrapper)));
    W(P(testWrapper)+16,uint32_t(P(testPhysical)));W(P(testPhysical),uint32_t(aimp::image+0x1013974));
    W(context.body+0x34D8,uint32_t(P(testExecutor)));W(P(testExecutor),uint32_t(aimp::image+0xEEDF24));
    W(P(testExecutor)+12,uint32_t(context.body));W(P(testExecutor)+16,context.id);
    W(aimp::image+0x1354678,uint32_t(P(testBindOwner)));W(P(testBindOwner),uint32_t(P(testBindContainer)));
    W(P(testBindContainer)+8,1);W(P(testBindContainer)+12,uint32_t(P(testBindPair)));
    W(P(testBindPair),uint32_t(P(testRefs[4])));W(P(testBindPair)+4,authored.parent);
    W(aimp::image+0xFE1D2C+12,uint32_t(aimp::image+0x561EF0));
    for(unsigned i=0;i<6;++i){const auto node=P(testNodes[i]);
        W(node,uint32_t(aimp::image+(i==5?0xDD08D8:0xFE1D2C)));W(node+12,authored.path.ids[i]);
        W(node+8,i?uint32_t(P(testRefs[i-1])):0);W(P(testRefs[i])+12,uint32_t(node));}
    W(P(testNodes[4])+0x2C,uint32_t(P(testChildren)));W(P(testChildren)+8,1);
    W(P(testChildren)+12,uint32_t(P(testChildArray)));W(P(testChildArray),uint32_t(P(testRefs[5])));
    aimp::NpcPositionActor actor;
    assert(aimp::npc_position_native::CaptureActor(aimp::image,entry,testGeneration,
        aimp::npc_position_native::Roster().data,aimp::npc_position_native::Roster().count,aimp::Read,actor));
    return actor;
}
void AdmissionAndReadback(){Setup();
    assert(!aimp::NativePlayerHealthSubmit(true,76,88,7,1,80));assert(!aimp::NativePlayerHealthSubmit(true,77,89,7,1,80));
    assert(!aimp::NativePlayerHealthSubmit(true,77,88,6,1,80));assert(!aimp::NativePlayerHealthSubmit(true,77,88,7,1,101));
    assert(aimp::NativePlayerHealthSubmit(true,77,88,7,1,80));assert(!commits);
    assert(aimp::NativeHealthSyncSuppress(context.body+0x320));assert(!aimp::NativeHealthSyncSuppress(context.local+0x320));
    aimp::NativeHealthSyncActorPhase(context.local);assert(!commits);
    aimp::NativeHealthSyncActorPhase(context.body);const auto s=aimp::NativePlayerHealthRead(true);
    assert(commits==1&&s.appliedRevision==1&&s.current==80&&!s.pending&&!s.failed);
    assert(aimp::NativePlayerHealthSubmit(true,77,88,7,1,80));aimp::NativeHealthSyncActorPhase(context.body);assert(commits==1);
    assert(!aimp::NativePlayerHealthSubmit(true,77,88,7,1,70));
    assert(aimp::NativePlayerHealthSubmit(false,77,88,7,1,60));aimp::NativeHealthSyncActorPhase(context.local);
    assert(commits==2&&aimp::NativePlayerHealthRead(false).current==60);
    aimp::NativePlayerHealthClear();assert(!aimp::NativeHealthSyncSuppress(context.body+0x320));
}
void ProvisionalLocalHealth(){Setup();
    assert(!aimp::NativePlayerHealthBootstrapBegin(77,100,200,1,7));
    // In the world that goes on (a change of clothes): this very generation, and its own player is held at once.
    assert(!aimp::NativePlayerHealthBootstrapBegin(77,100,200,1,8,true)&&aimp::NativePlayerHealthBootstrapBegin(77,100,200,1,7,true));
    aimp::NativeHealthSyncActorPhase(context.local);assert(aimp::NativePlayerHealthBootstrapRead().bound&&aimp::NativeHealthSyncSuppress(context.local+0x320));
    aimp::NativePlayerHealthBootstrapClear();assert(!aimp::NativeHealthSyncSuppress(context.local+0x320));
    assert(aimp::NativePlayerHealthBootstrapBegin(77,100,200,1,8));
    const auto start=aimp::bootstrap.state.startedAt;
    assert(aimp::NativePlayerHealthBootstrapBegin(77,100,200,1,8)&&aimp::bootstrap.state.startedAt==start);
    assert(!aimp::NativePlayerHealthBootstrapBegin(77,100,201,1,8));
    assert(!aimp::NativeHealthSyncSuppress(context.local+0x320)); // Old body is never provisionally owned.
    testGeneration=context.generation=admission.generation=8;
    W(context.local+0x33C,100u<<16);assert(!aimp::NativeHealthSyncSuppress(context.local+0x320)); // Initialization may restore HP.
    W(context.local+0x33C,(100u<<16)|100);contextValid=false; // No remote constructor/context is required.
    aimp::NativeHealthSyncActorPhase(context.local);
    auto s=aimp::NativePlayerHealthBootstrapRead();assert(s.bound&&s.active&&!s.failed&&s.id==1);
    assert(aimp::NativeHealthSyncSuppress(context.local+0x320)&&!aimp::NativeHealthSyncSuppress(context.body+0x320));
    const auto bound=aimp::bootstrap.state.boundAt;assert(aimp::NativePlayerHealthBootstrapBegin(77,100,200,1,8)&&aimp::bootstrap.state.boundAt==bound);
    contextValid=true;assert(aimp::NativePlayerHealthSubmit(false,77,88,8,1,75));aimp::NativeHealthSyncActorPhase(context.local);
    assert(commits==1&&aimp::NativePlayerHealthRead(false).appliedRevision==1);
    assert(!aimp::NativePlayerHealthBootstrapTransfer(77,100,201,1,88,8));
    assert(!aimp::NativePlayerHealthBootstrapTransfer(77,100,200,1,88,8)); // Binding/application is not loader readiness.
    assert(!aimp::NativePlayerHealthBootstrapWorldReady(77,100,200,1,8));
    checkpointReady=true;assert(aimp::NativePlayerHealthBootstrapWorldReady(77,100,200,1,8));
    assert(aimp::NativePlayerHealthBootstrapTransfer(77,100,200,1,88,8));
    s=aimp::NativePlayerHealthBootstrapRead();assert(s.transferred&&!s.active&&!s.failed);
    assert(aimp::NativeHealthSyncSuppress(context.local+0x320)); // Normal authority holds continuously.
    aimp::NativePlayerHealthClear();assert(!aimp::NativeHealthSyncSuppress(context.local+0x320));
    Setup();assert(aimp::NativePlayerHealthBootstrapBegin(77,100,200,1,8));testGeneration=8;
    assert(aimp::NativeHealthSyncSuppress(context.local+0x320));W(context.local+0x7C8,999);
    assert(!aimp::NativeHealthSyncSuppress(context.local+0x320)&&aimp::NativePlayerHealthBootstrapRead().failed);
    Setup();assert(aimp::NativePlayerHealthBootstrapBegin(77,100,200,1,8));testGeneration=8;
    assert(aimp::NativeHealthSyncSuppress(context.local+0x320));checkpointReady=true;
    assert(aimp::NativePlayerHealthBootstrapWorldReady(77,100,200,1,8));testTick+=aimp::session_timeouts::kBootstrapHoldMs+1;
    assert(!aimp::NativeHealthSyncSuppress(context.local+0x320)&&aimp::NativePlayerHealthBootstrapRead().failed);
    assert(!aimp::NativePlayerHealthBootstrapBegin(77,100,200,1,8));
    aimp::NativePlayerHealthBootstrapClear();assert(!aimp::NativePlayerHealthBootstrapRead().armed);
}
void BootstrapReadyPhaseAndFailureRetention(){Setup();
    assert(aimp::NativePlayerHealthBootstrapBegin(77,100,200,1,8));
    checkpointReady=true;assert(!aimp::NativePlayerHealthBootstrapWorldReady(77,100,200,1,8)&&!readinessChecks);
    testGeneration=8;assert(aimp::NativeHealthSyncSuppress(context.local+0x320));
    auto s=aimp::NativePlayerHealthBootstrapRead();const auto began=s.startedAt,bound=s.boundAt;
    // A fully initialized local body can appear long before checkpoint/NPC
    // readiness. It stays protected without consuming the admission lease
    // (session_timeouts::kBootstrapReadyMs, 45 s; was 15 s).
    testTick+=120000;assert(aimp::NativeHealthSyncSuppress(context.local+0x320));
    checkpointReady=false;assert(!aimp::NativePlayerHealthBootstrapWorldReady(77,100,200,1,8));
    s=aimp::NativePlayerHealthBootstrapRead();assert(s.active&&!s.failed&&!s.worldReady&&s.startedAt==began&&s.boundAt==bound);
    checkpointReady=true;
    assert(!aimp::NativePlayerHealthBootstrapWorldReady(77,100,201,1,8));
    assert(!aimp::NativePlayerHealthBootstrapWorldReady(78,100,200,1,8));
    assert(!aimp::NativePlayerHealthBootstrapWorldReady(77,100,200,2,8));
    assert(!aimp::NativePlayerHealthBootstrapRead().worldReady);
    assert(aimp::NativePlayerHealthBootstrapWorldReady(77,100,200,1,8));const auto ready=testTick;
    testTick+=aimp::session_timeouts::kBootstrapHoldMs-1;assert(aimp::NativePlayerHealthBootstrapWorldReady(77,100,200,1,8));
    s=aimp::NativePlayerHealthBootstrapRead();assert(s.worldReady&&s.readyAt==ready&&s.active&&!s.failed);
    const auto checks=readinessChecks;checkpointReady=false;
    assert(aimp::NativePlayerHealthBootstrapWorldReady(77,100,200,1,8)&&readinessChecks==checks); // The exact receipt is immutable.
    testTick+=2;assert(!aimp::NativeHealthSyncSuppress(context.local+0x320));
    s=aimp::NativePlayerHealthBootstrapRead();assert(s.failed&&!s.active&&!strcmp(s.reason,"bootstrap_local_health_timeout"));
    const auto failure=s.lastFailure;assert(failure.recorded&&failure.authority==77&&failure.hostNonce==100&&failure.clientNonce==200&&
        failure.sequence==1&&failure.generation==8&&failure.id==1&&failure.startedAt==began&&failure.boundAt==bound&&
        failure.readyAt==ready&&failure.failedAt==testTick);
    ++testGeneration;++testTick;s=aimp::NativePlayerHealthBootstrapRead();
    assert(s.failed&&s.failedAt==failure.failedAt&&!strcmp(s.reason,failure.reason));
    aimp::NativePlayerHealthBootstrapClear();aimp::NativePlayerHealthBootstrapClear();
    s=aimp::NativePlayerHealthBootstrapRead();assert(!s.armed&&!s.bound&&!s.active&&!s.transferred&&!s.failed&&!s.worldReady&&
        !s.authority&&!s.generation&&!s.readyAt&&s.lastFailure.recorded&&s.lastFailure.failedAt==failure.failedAt&&
        !strcmp(s.lastFailure.reason,failure.reason)&&s.lastFailure.generation==8);
    assert(!aimp::NativeHealthSyncSuppress(context.local+0x320)); // Diagnostic history is never authority.
    assert(aimp::NativePlayerHealthBootstrapBegin(77,101,201,2,10));
    assert(aimp::NativePlayerHealthBootstrapRead().lastFailure.failedAt==failure.failedAt);

    Setup();testTick=0xfffffff0;assert(aimp::NativePlayerHealthBootstrapBegin(77,100,200,1,8));
    testGeneration=8;assert(aimp::NativeHealthSyncSuppress(context.local+0x320));
    testTick+=135001;assert(!aimp::NativeHealthSyncSuppress(context.local+0x320));
    s=aimp::NativePlayerHealthBootstrapRead();assert(s.failed&&!s.worldReady&&!strcmp(s.reason,"bootstrap_world_ready_timeout"));
    checkpointReady=true;assert(!aimp::NativePlayerHealthBootstrapWorldReady(77,100,200,1,8)); // Late ready cannot revive it.

    Setup();assert(aimp::NativePlayerHealthBootstrapBegin(77,100,200,1,8));testGeneration=8;
    checkpointReady=replaceDuringReady=true;assert(!aimp::NativePlayerHealthBootstrapWorldReady(77,100,200,1,8));
    s=aimp::NativePlayerHealthBootstrapRead();assert(s.failed&&!s.worldReady&&!strcmp(s.reason,"bootstrap_generation_changed"));
}
void ReplacementAndTimeout(){Setup();
    assert(aimp::NativePlayerHealthSubmit(true,77,88,7,1,80));W(context.body+0x7C8,999);
    aimp::NativeHealthSyncActorPhase(context.body);assert(!commits&&aimp::NativePlayerHealthRead(true).failed);
    assert(!aimp::NativeHealthSyncSuppress(context.body+0x320));
    Setup();assert(aimp::NativePlayerHealthSubmit(false,77,88,7,1,70));testGeneration=8;
    aimp::NativeHealthSyncActorPhase(context.local);assert(!commits&&aimp::NativePlayerHealthRead(false).failed);
    // Latest-wins absolute HP: an outcome delayed by a 2 s stall still applies.
    Setup();assert(aimp::NativePlayerHealthSubmit(true,77,88,7,1,80));aimp::players[1].received=GetTickCount()-2001;
    aimp::NativeHealthSyncActorPhase(context.body);
    {const auto late=aimp::NativePlayerHealthRead(true);assert(commits==1&&late.appliedRevision==1&&!late.failed);}
    Setup();assert(aimp::NativePlayerHealthSubmit(true,77,88,7,1,80));aimp::players[1].received=GetTickCount()-(aimp::session_timeouts::kNativeApplicationMs+1);
    aimp::NativeHealthSyncActorPhase(context.body);const auto expired=aimp::NativePlayerHealthRead(true);
    assert(!commits&&expired.failed&&expired.current==100&&expired.maximum==100&&!expired.appliedRevision);
    Setup();assert(aimp::NativePlayerHealthSubmit(true,77,88,7,1,80));aimp::NativePlayerHealthClear();
    aimp::NativeHealthSyncActorPhase(context.body);assert(!commits);
}
void MatchingHealthAfterSchedulingGap(){Setup();
    assert(aimp::NativePlayerHealthSubmit(true,77,88,7,1,100));aimp::players[1].received=GetTickCount()-2500;
    aimp::NativeHealthSyncActorPhase(context.body);auto player=aimp::NativePlayerHealthRead(true);
    assert(!commits&&!player.failed&&!player.pending&&player.current==100&&player.maximum==100&&player.appliedRevision==1);
    assert(aimp::NativePlayerHealthSubmit(true,77,88,7,2,80));
    // A differing value expires only after the native application lease.
    const auto received=aimp::players[1].received=GetTickCount()-(aimp::session_timeouts::kNativeApplicationMs+1);
    assert(aimp::NativePlayerHealthSubmit(true,77,88,7,3,80)&&aimp::players[1].received==received);
    assert(aimp::NativePlayerHealthRead(true).appliedRevision==1); // Receipt/coalescing is never an ACK.
    aimp::NativeHealthSyncActorPhase(context.body);player=aimp::NativePlayerHealthRead(true);
    assert(!commits&&player.failed&&player.current==100&&player.maximum==100&&player.appliedRevision==1);

    const aimp::npc_position::Epoch epoch{11,22,7,7};auto actor=SetupAndroid();
    assert(aimp::NativeHealthSyncSubmit(actor,77,epoch,1,100));aimp::slots[0].received=GetTickCount()-2500;
    aimp::NativeHealthSyncActorPhase(actor.body);auto row=aimp::NativeHealthSyncRead().rows[0];
    assert(!commits&&!row.failed&&!row.pending&&row.current==100&&row.maximum==100&&row.appliedRevision==1);
    assert(aimp::NativeHealthSyncSubmit(actor,77,epoch,2,100));
    const auto pendingAt=aimp::slots[0].received=GetTickCount()-2500;
    assert(aimp::NativeHealthSyncSubmit(actor,77,epoch,3,100)&&aimp::slots[0].received==pendingAt);
    assert(aimp::NativeHealthSyncRead().rows[0].pending&&aimp::NativeHealthSyncRead().rows[0].appliedRevision==1);
    aimp::NativeHealthSyncActorPhase(actor.body);row=aimp::NativeHealthSyncRead().rows[0];
    assert(!commits&&!row.failed&&!row.pending&&row.appliedRevision==3&&row.current==100);

    assert(aimp::NativeHealthSyncSubmit(actor,77,epoch,4,80));W(actor.body+0x33C,(100u<<16)|90);
    const auto divergentAt=aimp::slots[0].received=GetTickCount()-(aimp::session_timeouts::kNativeApplicationMs+1);
    assert(aimp::NativeHealthSyncSubmit(actor,77,epoch,5,80)&&aimp::slots[0].received==divergentAt);
    assert(aimp::NativeHealthSyncRead().rows[0].current==100); // Preserve last phase readback until the next phase.
    aimp::NativeHealthSyncActorPhase(actor.body);row=aimp::NativeHealthSyncRead().rows[0];
    assert(!commits&&row.failed&&!row.pending&&row.appliedRevision==3&&row.current==90&&row.maximum==100);
    assert(!std::strcmp(row.reason,"native_phase_timeout")&&(aimp::Word(actor.body+0x33C)&65535)==90);
    actor=SetupAndroid();assert(aimp::NativeHealthSyncSubmit(actor,77,epoch,1,100));
    aimp::slots[0].received=GetTickCount()-2500;W(actor.body+0x7C8,999);
    aimp::NativeHealthSyncActorPhase(actor.body);row=aimp::NativeHealthSyncRead().rows[0];
    assert(!commits&&row.failed&&!row.appliedRevision&&!std::strcmp(row.reason,"native_identity_changed"));
    actor=SetupAndroid();assert(aimp::NativeHealthSyncSubmit(actor,77,epoch,1,100));
    assert(!aimp::NativeHealthSyncSubmit(actor,78,epoch,2,100));
    ++testGeneration;aimp::NativeHealthSyncActorPhase(actor.body);row=aimp::NativeHealthSyncRead().rows[0];
    assert(!commits&&row.failed&&!row.appliedRevision); // Matching HP never admits a replacement lifetime.
}
void AndroidNativeDeathProof(){const aimp::npc_position::Epoch epoch{11,22,7,7};auto actor=SetupAndroid();
    assert(aimp::NativeHealthSyncSubmit(actor,77,epoch,1,60));aimp::NativeHealthSyncActorPhase(actor.body);
    auto row=aimp::NativeHealthSyncRead().rows[0];assert(commits==1&&row.current==60&&row.appliedRevision==1&&!row.failed);
    assert(aimp::NativeHealthSyncSubmit(actor,77,epoch,2,0));aimp::NativeHealthSyncActorPhase(actor.body);
    row=aimp::NativeHealthSyncRead().rows[0];assert(commits==2&&row.current==0&&row.deathRequested&&row.appliedRevision==2&&!row.failed);
    W(actor.body+0x2FF4,0);assert(aimp::NativeHealthSyncSubmit(actor,77,epoch,3,0));
    aimp::slots[0].received=GetTickCount()-2500;aimp::NativeHealthSyncActorPhase(actor.body);
    row=aimp::NativeHealthSyncRead().rows[0];assert(commits==2&&!row.failed&&row.appliedRevision==3&&row.deathRequested);
    assert(aimp::NativeHealthSyncSubmit(actor,77,epoch,4,50));aimp::NativeHealthSyncActorPhase(actor.body);
    row=aimp::NativeHealthSyncRead().rows[0];assert(commits==2&&row.failed&&row.current==0&&row.appliedRevision==3);

    actor=SetupAndroid();assert(aimp::NativeHealthSyncSubmit(actor,77,epoch,1,0));
    aimp::slots[0].received=GetTickCount()-(aimp::session_timeouts::kNativeApplicationMs+1);aimp::NativeHealthSyncActorPhase(actor.body);
    row=aimp::NativeHealthSyncRead().rows[0];assert(!commits&&row.failed&&row.current==100&&!row.deathRequested&&!row.appliedRevision);
    actor=SetupAndroid();W(actor.body+0x33C,100u<<16);assert(aimp::NativeHealthSyncSubmit(actor,77,epoch,1,0));
    aimp::NativeHealthSyncActorPhase(actor.body);assert(aimp::NativeHealthSyncRead().rows[0].pending);
    const auto waitingAt=aimp::slots[0].received=GetTickCount()-(aimp::session_timeouts::kNativeApplicationMs+1);
    assert(aimp::NativeHealthSyncSubmit(actor,77,epoch,2,0)&&aimp::slots[0].received==waitingAt);
    aimp::NativeHealthSyncActorPhase(actor.body);row=aimp::NativeHealthSyncRead().rows[0];
    assert(!commits&&row.failed&&row.current==0&&row.maximum==100&&!row.appliedRevision&&!row.deathRequested);
    assert(!std::strcmp(row.reason,"native_death_unproven"));
    actor=SetupAndroid();W(actor.body+0x33C,100u<<16);InstallDeathRequest(actor.body);
    assert(aimp::NativeHealthSyncSubmit(actor,77,epoch,1,0));aimp::slots[0].received=GetTickCount()-2500;
    aimp::NativeHealthSyncActorPhase(actor.body);row=aimp::NativeHealthSyncRead().rows[0];
    assert(!commits&&!row.failed&&!row.pending&&row.appliedRevision==1&&row.deathRequested);
}
void DeathAndNoResurrection(){Setup();
    assert(aimp::NativePlayerHealthSubmit(true,77,88,7,1,0));aimp::NativeHealthSyncActorPhase(context.body);
    auto s=aimp::NativePlayerHealthRead(true);assert(commits==1&&s.current==0&&s.deathRequested&&s.appliedRevision==1);
    assert(aimp::NativePlayerHealthSubmit(true,77,88,7,2,50));aimp::NativeHealthSyncActorPhase(context.body);
    assert(commits==1&&aimp::NativePlayerHealthRead(true).failed);
    Setup();refuseDeath=true;assert(aimp::NativePlayerHealthSubmit(true,77,88,7,1,0));aimp::NativeHealthSyncActorPhase(context.body);
    s=aimp::NativePlayerHealthRead(true);assert(commits==1&&s.failed&&!s.appliedRevision&&!s.deathRequested);
}
void LethalLocalWaitsForPairedGrab(){Setup();
    // The host's Alien killed the client inside its grab: the client's lethal
    // HP waits while the replica's grab of this exact local player is pending.
    victimPending=context.local;
    assert(aimp::NativePlayerHealthSubmit(false,77,88,7,1,0));aimp::NativeHealthSyncActorPhase(context.local);
    auto s=aimp::NativePlayerHealthRead(false);
    assert(!commits&&s.pending&&!s.failed&&!s.appliedRevision&&!std::strcmp(s.reason,"waiting_paired_grab_before_death"));
    victimPending=0;aimp::NativeHealthSyncActorPhase(context.local);s=aimp::NativePlayerHealthRead(false);
    assert(commits==1&&s.appliedRevision==1&&!s.current&&!s.pending&&!s.failed);
    // A positive HP never waits, and neither does the copy's lane.
    Setup();victimPending=context.local;
    assert(aimp::NativePlayerHealthSubmit(false,77,88,7,1,60));aimp::NativeHealthSyncActorPhase(context.local);
    assert(commits==1&&aimp::NativePlayerHealthRead(false).current==60);
    Setup();victimPending=context.body;
    assert(aimp::NativePlayerHealthSubmit(true,77,88,7,1,0));aimp::NativeHealthSyncActorPhase(context.body);
    assert(commits==1&&!aimp::NativePlayerHealthRead(true).current);
}
void MissingNativeManager(){Setup();
    assert(aimp::NativePlayerHealthSubmit(true,77,88,7,1,80));W(aimp::image+0x134EF40,0);
    aimp::NativeHealthSyncActorPhase(context.body);assert(!commits&&aimp::NativePlayerHealthRead(true).pending);
    W(aimp::image+0x134EF40,uint32_t(P(testImage)));aimp::NativeHealthSyncActorPhase(context.body);
    assert(commits==1&&aimp::NativePlayerHealthRead(true).appliedRevision==1);
}
void EqualZeroRequiresDeathProof(){Setup();W(context.body+0x33C,100u<<16);
    assert(aimp::NativePlayerHealthSubmit(true,77,88,7,1,0));aimp::NativeHealthSyncActorPhase(context.body);
    auto s=aimp::NativePlayerHealthRead(true);assert(!commits&&s.pending&&!s.failed&&!s.appliedRevision&&!s.deathRequested);
    aimp::players[1].received=GetTickCount()-(aimp::session_timeouts::kNativeApplicationMs+1);aimp::NativeHealthSyncActorPhase(context.body);
    s=aimp::NativePlayerHealthRead(true);assert(!commits&&s.failed&&!s.appliedRevision&&!std::strcmp(s.reason,"native_death_unproven"));
    Setup();W(context.body+0x33C,100u<<16);
    assert(aimp::NativePlayerHealthSubmit(true,77,88,7,1,0));aimp::NativeHealthSyncActorPhase(context.body);
    assert(aimp::NativePlayerHealthRead(true).pending);InstallDeathRequest(context.body);
    aimp::NativeHealthSyncActorPhase(context.body);s=aimp::NativePlayerHealthRead(true);
    assert(!commits&&!s.pending&&!s.failed&&s.appliedRevision==1&&s.deathRequested);
    W(context.body+0x2FF4,0); // Completed native request retired; exact prior proof remains.
    assert(aimp::NativePlayerHealthSubmit(true,77,88,7,2,0));aimp::NativeHealthSyncActorPhase(context.body);
    s=aimp::NativePlayerHealthRead(true);assert(!commits&&s.appliedRevision==2&&s.deathRequested&&!s.failed);
    aimp::NativePlayerHealthClear();assert(aimp::NativePlayerHealthSubmit(true,77,88,7,1,0));
    aimp::NativeHealthSyncActorPhase(context.body);s=aimp::NativePlayerHealthRead(true);
    assert(s.pending&&!s.appliedRevision&&!s.deathRequested); // No inherited proof across Clear.
}
void RetireForDeath(){
    admission.active=admission.baseline=false;admission.restartRequired=true;
    std::strcpy(admission.reason,"player_death_restart_required");
    W(context.local+0x33C,100u<<16);
}
void TerminalHealthLease(){Setup();
    assert(!aimp::NativePlayerHealthBeginTerminalDrain(77,88,7));
    RetireForDeath();assert(!aimp::NativePlayerHealthSubmit(true,77,88,7,1,0));
    assert(!aimp::NativePlayerHealthBeginTerminalDrain(76,88,7));
    assert(!aimp::NativePlayerHealthBeginTerminalDrain(77,89,7));
    assert(!aimp::NativePlayerHealthBeginTerminalDrain(77,88,8));
    admission.verified=0;assert(!aimp::NativePlayerHealthBeginTerminalDrain(77,88,7));admission.verified=1;
    assert(aimp::NativePlayerHealthBeginTerminalDrain(77,88,7));
    assert(aimp::NativePlayerHealthTerminalDrainActive());
    const auto began=aimp::terminalDrain.startedAt;
    assert(aimp::NativePlayerHealthBeginTerminalDrain(77,88,7)&&aimp::terminalDrain.startedAt==began);
    assert(!aimp::NativePlayerHealthSubmit(true,77,88,7,1,80)); // No positive write after retirement.
    assert(aimp::NativePlayerHealthSubmit(true,77,88,7,1,100));
    aimp::NativeHealthSyncActorPhase(context.body);assert(!commits&&aimp::NativePlayerHealthRead(true).appliedRevision==1);
    assert(aimp::NativePlayerHealthSubmit(true,77,88,7,2,0));aimp::NativeHealthSyncActorPhase(context.body);
    assert(commits==1&&aimp::NativePlayerHealthRead(true).appliedRevision==2);
    assert(!aimp::NativePlayerHealthSubmit(true,77,88,7,3,100));
    aimp::terminalDrain.startedAt=GetTickCount()-5000;
    assert(!aimp::NativePlayerHealthTerminalDrainActive()&&!aimp::NativePlayerHealthBeginTerminalDrain(77,88,7));
    assert(!aimp::NativePlayerHealthSubmit(true,77,88,7,3,0));
    Setup();RetireForDeath();std::strcpy(admission.reason,"native_ownership_gate_lost_restart_required");
    assert(!aimp::NativePlayerHealthBeginTerminalDrain(77,88,7));
    Setup();RetireForDeath();assert(aimp::NativePlayerHealthBeginTerminalDrain(77,88,7));W(context.body+0x7C8,999);
    assert(!aimp::NativePlayerHealthTerminalDrainActive()&&!aimp::NativePlayerHealthSubmit(true,77,88,7,1,0));
}
void TerminalSupersession(){Setup();
    assert(aimp::NativePlayerHealthSubmit(true,77,88,7,1,80));RetireForDeath();
    aimp::NativeHealthSyncActorPhase(context.body);assert(!commits&&aimp::NativePlayerHealthRead(true).failed);
    assert(aimp::NativePlayerHealthBeginTerminalDrain(77,88,7));
    assert(aimp::NativePlayerHealthSubmit(true,77,88,7,2,0));aimp::NativeHealthSyncActorPhase(context.body);
    assert(commits==1&&aimp::NativePlayerHealthRead(true).appliedRevision==2);
    Setup();assert(aimp::NativePlayerHealthSubmit(true,77,88,7,1,100));RetireForDeath();
    aimp::NativeHealthSyncActorPhase(context.body);assert(aimp::NativePlayerHealthRead(true).failed);
    assert(aimp::NativePlayerHealthBeginTerminalDrain(77,88,7));
    assert(aimp::NativePlayerHealthSubmit(true,77,88,7,1,100));aimp::NativeHealthSyncActorPhase(context.body);
    assert(!commits&&aimp::NativePlayerHealthRead(true).appliedRevision==1&&!aimp::NativePlayerHealthRead(true).failed);
    aimp::NativePlayerHealthClear();assert(!aimp::NativePlayerHealthTerminalDrainActive());
    Setup();assert(aimp::NativePlayerHealthSubmit(true,77,88,7,1,0));RetireForDeath();
    aimp::NativeHealthSyncActorPhase(context.body);assert(!commits&&aimp::NativePlayerHealthRead(true).failed);
    assert(aimp::NativePlayerHealthBeginTerminalDrain(77,88,7));
    assert(aimp::NativePlayerHealthSubmit(true,77,88,7,1,0));aimp::NativeHealthSyncActorPhase(context.body);
    assert(commits==1&&aimp::NativePlayerHealthRead(true).appliedRevision==1&&!aimp::NativePlayerHealthRead(true).failed);
}
void TerminalSurvivorProtection(){Setup();RetireForDeath();
    W(context.local+0x33C,(100u<<16)|100);assert(!aimp::NativePlayerHealthBeginTerminalDrain(77,88,7));
    W(context.local+0x33C,100u<<16);
    assert(!aimp::NativeHealthSyncSuppress(context.body+0x320));
    assert(aimp::NativePlayerHealthBeginTerminalDrain(77,88,7));
    assert(aimp::terminalDrain.survivorMask==2&&aimp::terminalDrain.remote.row.current==100&&aimp::terminalDrain.remote.row.maximum==100);
    assert(aimp::NativeHealthSyncSuppress(context.body+0x320));
    assert(!aimp::NativeHealthSyncSuppress(context.local+0x320)); // Dead body's original pipeline is untouched.
    assert(!aimp::NativeHealthSyncSuppress(context.body+0x324)); // Unrelated component is not owned.
    aimp::Health(reinterpret_cast<void*>(context.body+0x320),nullptr,40,0);
    assert(!commits&&(aimp::Word(context.body+0x33C)&65535)==100); // Unowned native commit refused before writes.
    const auto began=aimp::terminalDrain.startedAt;
    assert(aimp::NativePlayerHealthBeginTerminalDrain(77,88,7)&&aimp::terminalDrain.startedAt==began);
    assert(aimp::terminalDrain.remote.row.current==100&&aimp::terminalDrain.survivorMask==2);
    // Reentrant callbacks inspect the already-owned health lock. Authoritative
    // same-component commits preserve the narrow existing applying bypass.
    AcquireSRWLockExclusive(&aimp::lock);aimp::executionFence=true;
    assert(aimp::NativeHealthSyncSuppress(context.body+0x320));aimp::applying=context.body+0x320;
    assert(!aimp::NativeHealthSyncSuppress(context.body+0x320));aimp::applying=0;aimp::executionFence=false;
    ReleaseSRWLockExclusive(&aimp::lock);
    W(context.body+0x33C,100u<<16);assert(!aimp::NativeHealthSyncSuppress(context.body+0x320)); // Never hold a later-dead survivor.
    W(context.body+0x33C,(100u<<16)|100);W(context.body+0x7C8,999);
    assert(!aimp::NativeHealthSyncSuppress(context.body+0x320)); // Replacement cannot inherit the hold.
    Setup();RetireForDeath();assert(aimp::NativePlayerHealthBeginTerminalDrain(77,88,7));
    aimp::terminalDrain.startedAt=GetTickCount()-5000;
    assert(!aimp::NativeHealthSyncSuppress(context.body+0x320)&&!aimp::NativePlayerHealthBeginTerminalDrain(77,88,7));
    Setup();RetireForDeath();assert(aimp::NativePlayerHealthBeginTerminalDrain(77,88,7));aimp::NativePlayerHealthClear();
    assert(!aimp::NativeHealthSyncSuppress(context.body+0x320)&&!aimp::NativePlayerHealthTerminalDrainActive());
    // Either lane may survive; the mask is derived from native HP, never from
    // the remote/local label or which peer happens to host the session.
    Setup();RetireForDeath();W(context.local+0x33C,(100u<<16)|65);W(context.body+0x33C,100u<<16);
    assert(aimp::NativePlayerHealthBeginTerminalDrain(77,88,7)&&aimp::terminalDrain.survivorMask==1);
    assert(aimp::NativeHealthSyncSuppress(context.local+0x320)&&!aimp::NativeHealthSyncSuppress(context.body+0x320));
}
void __fastcall SourceCommitDouble(void* self,void*,uint32_t health,uintptr_t){
    W(P(self)+0x1C,(100u<<16)|health);++commits;
}
void HostAlienOutcomeRetention(){Setup();
    capturedAlien.body=context.body;capturedAlien.id=context.id;capturedAlien.generation=testGeneration;
    capturedAlien.entry=P(&alienEntry);capturedAlien.physical=context.body+0x100;
    // SourceActorSame intentionally uses the production rooted authored-path
    // validator. Match the supported M07 identity instead of an invalid toy
    // path, while keeping the native capture/commit boundaries explicit doubles.
    capturedAlien.path=aimp::authored_alien::Candidate().path;
    W(context.body+0x54,aimp::authored_alien::Candidate().leaf);
    W(context.body+0x58,aimp::authored_alien::Candidate().parent);
    capturedAlien.health=capturedAlien.maxHealth=100;alienEntry=uint32_t(context.body);alienCapture=true;
    W(P(testProfiles[0])+4,1);
    auto invalid=capturedAlien;invalid.path.ids[0]=12;
    assert(!aimp::NativeAlienHealthSourceObserve(invalid));
    assert(aimp::NativeAlienHealthSourceObserve(capturedAlien));
    auto receipt=aimp::NativeAlienHealthSourceRead(capturedAlien);assert(receipt.valid&&!receipt.failed&&!receipt.revision&&receipt.health==100);
    aimp::original=reinterpret_cast<aimp::Commit>(&SourceCommitDouble);
    aimp::Health(reinterpret_cast<void*>(context.body+0x320),nullptr,0,0);
    receipt=aimp::NativeAlienHealthSourceRead(capturedAlien);assert(commits==1&&receipt.valid&&!receipt.failed&&receipt.health==0&&receipt.revision==1);
    // Already-read native HP0 must survive the body disappearing before the
    // next channel sample. No replacement body is read to recreate the receipt.
    alienEntry=0;alienCapture=false;
    receipt=aimp::NativeAlienHealthSourceRead(capturedAlien);assert(receipt.valid&&receipt.health==0&&receipt.revision==1);
    auto replacement=capturedAlien;++replacement.id;assert(!aimp::NativeAlienHealthSourceRead(replacement).valid);
    aimp::NativeHealthSyncResetAndroid();assert(aimp::NativeAlienHealthSourceRead(capturedAlien).valid);
    ++testGeneration;assert(!aimp::NativeAlienHealthSourceRead(capturedAlien).valid);--testGeneration;
    aimp::NativeHealthSyncRemove(capturedAlien.path);assert(!aimp::NativeAlienHealthSourceRead(capturedAlien).valid);
}
}
DWORD HealthTestTick(){return testTick;}
namespace aimp {
uint32_t CharacterSpawnGeneration(){return testGeneration;}
bool CheckpointWorldReady(uint32_t generation){
    const auto* section=reinterpret_cast<CRITICAL_SECTION*>(image+0x134EF48);
    assert(P(section->OwningThread)==GetCurrentThreadId()&&section->RecursionCount>0);
    assert(TryAcquireSRWLockExclusive(&lock));ReleaseSRWLockExclusive(&lock); // No health lock crosses readiness capture.
    ++readinessChecks;if(replaceDuringReady)++testGeneration;
    return checkpointReady&&generation+(replaceDuringReady?1u:0u)==testGeneration;
}
bool FullPlayerCopyContext(FullPlayerNativeContext& out,bool){out=context;return contextValid;}
FullPlayerRemoteSnapshot FullPlayerRemoteGetSnapshot(){return admission;}
bool FullPlayerDamageInstall(uintptr_t){return true;}
bool AlienReplicaOwnerOwns(uintptr_t){return false;}
bool AlienReplicaOwnerIdentity(const AlienReplicaOwnerBinding&,bool){return false;}
bool AlienReplicaOwnerMatches(const AlienReplicaOwnerBinding&){return false;}
bool AlienReplicaOwnerCapture(NpcPositionActor& out){out=capturedAlien;return alienCapture;}
void NpcPairedNativeSourceDeath(uintptr_t,uint32_t,uint32_t){}
bool NpcPairedNativeVictimBeginPending(uintptr_t body){return body&&body==victimPending;}
bool HookFunction(void*,void*,void**){return false;}
void LogWrite(const char*,const char*,...){}
}
int main(){AdmissionAndReadback();ProvisionalLocalHealth();BootstrapReadyPhaseAndFailureRetention();ReplacementAndTimeout();MatchingHealthAfterSchedulingGap();AndroidNativeDeathProof();DeathAndNoResurrection();LethalLocalWaitsForPairedGrab();MissingNativeManager();EqualZeroRequiresDeathProof();TerminalHealthLease();TerminalSupersession();TerminalSurvivorProtection();HostAlienOutcomeRetention();
    DeleteCriticalSection(reinterpret_cast<CRITICAL_SECTION*>(aimp::image+0x134EF48));
    std::puts("native_health_sync: exact admission, phase readback, dedup, death request, no resurrection, timeout and replacement adapter tests PASS");}
