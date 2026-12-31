// Production native owner with bounded in-process native-memory doubles.
// This does not run the game, install hooks or prove native AI convergence.
#include <windows.h>
DWORD SourceTestNow();
#define GetTickCount SourceTestNow
#include "../src/game/alien_replica_owner.cpp"
#include "npc_lifecycle_test_stubs.h"
#undef GetTickCount
#include <cassert>
#include <cstdio>
namespace {
uint32_t testNow=1000,testGeneration=7;
bool traversalIdle=true,traversalEnroll=true,pairOwned=false,pairEnroll=true,hidingOwned=false;
unsigned traversalEnrollCalls=0,pairEnrollCalls=0;
unsigned char body[0x5000]{},player[0x5000]{},executor[32]{},profile[16]{},wrapper[32]{},physical[0x200]{};
unsigned char world[16]{},playerManager[0x90]{},players[8]{},manager[16]{},pool[16]{};
unsigned char lookupOwner[16]{},container[16]{},table[8]{},parentAllocation[16]{},leafAllocation[16]{};
unsigned char nodes[6][0x100]{},refs[5][16]{},children[16]{},childItems[8]{};
unsigned char sentinels[2][16]{},requestNode[16]{},request[64]{};
unsigned char debugNode[32]{},debugChildren[16]{},debugChild[16]{};
unsigned char pairAction[16]{};
bool allocated=false;
uintptr_t P(void* p){return reinterpret_cast<uintptr_t>(p);}
void W(uintptr_t at,unsigned offset,uint32_t value){memcpy(reinterpret_cast<void*>(at+offset),&value,4);}
void Queue(unsigned type){
    W(P(request),0x10,type);W(P(request),0x14,uint32_t(P(body)+0x2CD0));
    W(P(sentinels[0]),0,uint32_t(P(requestNode)));W(P(requestNode),0,uint32_t(P(sentinels[0])));
    W(P(requestNode),8,uint32_t(P(request)));W(P(body),0x2CD8,1);
}
void Unqueue(){W(P(sentinels[0]),0,uint32_t(P(sentinels[0])));W(P(body),0x2CD8,0);}
aimp::NpcPositionActor Setup(){
    using namespace aimp;
    if(!base)base=P(VirtualAlloc(nullptr,0x1400000,MEM_COMMIT|MEM_RESERVE,PAGE_READWRITE));
    assert(base);if(allocated)DeleteCriticalSection(reinterpret_cast<CRITICAL_SECTION*>(base+0x134EF48));
    memset(reinterpret_cast<void*>(base),0,0x1400000);InitializeCriticalSection(reinterpret_cast<CRITICAL_SECTION*>(base+0x134EF48));allocated=true;
    memset(body,0,sizeof(body));memset(player,0,sizeof(player));memset(nodes,0,sizeof(nodes));memset(refs,0,sizeof(refs));
    owner={};primed={};sourceAdmission={};bootstrapPrimed=false;ownRequest=0;installed=idleHook=requestHook=true;
    testNow=1000;testGeneration=7;traversalIdle=traversalEnroll=pairEnroll=true;pairOwned=hidingOwned=false;
    traversalEnrollCalls=pairEnrollCalls=0;
    W(base,0x134EF40,uint32_t(P(manager)));W(base,0x134EF3C,uint32_t(P(pool)));
    W(base,0x12F0C88,uint32_t(P(world)));W(P(world),8,uint32_t(P(playerManager)));
    W(P(playerManager),0x80,uint32_t(P(players)));W(P(playerManager),0x84,1);W(P(players),0,uint32_t(P(player)));
    W(P(player),0x50,1);W(P(player),0x7C8,123);
    const auto& expected=authored_alien::Candidate();
    W(base,0x1354678,uint32_t(P(lookupOwner)));W(P(lookupOwner),0,uint32_t(P(container)));
    W(P(container),8,1);W(P(container),12,uint32_t(P(table)));
    W(P(table),0,uint32_t(P(parentAllocation)));W(P(table),4,expected.parent);
    W(base+0xFE1D2C,12,uint32_t(base+0x561EF0));
    for(unsigned i=0;i<6;++i){
        W(P(nodes[i]),0,uint32_t(base+(i?0xFE1D2C:0xDD08D8)));W(P(nodes[i]),12,expected.path.ids[5-i]);
        if(i<5){W(P(nodes[i]),8,uint32_t(P(refs[i])));W(P(refs[i]),12,uint32_t(P(nodes[i+1])));}
    }
    W(P(parentAllocation),12,uint32_t(P(nodes[1])));W(P(leafAllocation),12,uint32_t(P(nodes[0])));
    W(P(nodes[1]),0x2C,uint32_t(P(children)));W(P(children),8,1);W(P(children),12,uint32_t(P(childItems)));
    W(P(childItems),0,uint32_t(P(leafAllocation)));
    W(P(nodes[0]),0xD4,42);W(P(nodes[0]),0xE4,uint32_t(P(body)));W(P(nodes[0]),0xE8,42);
    W(P(body),0,uint32_t(base+0xEF5D80));W(P(body),0x50,42);W(P(body),0x54,expected.leaf);W(P(body),0x58,expected.parent);
    W(P(body),0x64,uint32_t(P(profile)));W(P(profile),4,1);W(P(body),0x7C8,456);
    W(P(body),0x33C,(6400u<<16)|6400u);W(P(body),0x2CD0,uint32_t(P(body)));W(P(body),0x2CF0,1);
    W(P(body),0x34D8,uint32_t(P(executor)));W(P(executor),0,uint32_t(base+0xEEDF24));
    W(P(executor),12,uint32_t(P(body)));W(P(executor),16,42);
    for(unsigned i=0;i<2;++i){W(P(body),0x2CD4+i*12,uint32_t(P(sentinels[i])));W(P(body),0x2CD8+i*12,0);W(P(sentinels[i]),0,uint32_t(P(sentinels[i])));}
    W(base+0x1307A48,0,uint32_t(P(body)));W(base+0x1307A48,12,uint32_t(P(wrapper)));
    W(P(wrapper),16,uint32_t(P(physical)));W(P(physical),0,uint32_t(base+0x1013974));
    W(P(debugNode),0,uint32_t(base+0xEE4870));W(P(debugNode),16,2);W(P(debugNode),12,uint32_t(P(debugChildren)));
    W(P(debugChildren),4,uint32_t(P(debugChild)));W(P(debugChild),0,uint32_t(base+0xEC2C10));
    NpcPositionActor actor;assert(AlienReplicaOwnerCapture(actor));assert(actor.id==42&&actor.body==P(body));return actor;
}
constexpr uint64_t Host=100;
void Reserve(const aimp::NpcPositionActor& actor){
    assert(aimp::AlienReplicaOwnerSourceBegin(Host,actor));
    assert(aimp::AlienReplicaOwnerBootstrapPrime(Host,actor.generation));
}
void Ready(const aimp::NpcPositionActor& actor){
    aimp::AlienReplicaOwnerActorPhase(actor.body);
    assert(aimp::AlienReplicaOwnerIdleOverride(P(debugNode),actor.body));
    assert(aimp::AlienReplicaOwnerSourceRead(Host,actor).ready);
}
void NaturalActionBarrier(){
    using namespace aimp;const auto actor=Setup();Queue(1);W(actor.body,0x2CF0,3);Reserve(actor);
    const auto started=sourceAdmission.started;testNow+=2000;assert(AlienReplicaOwnerSourceBegin(Host,actor)&&sourceAdmission.started==started);
    AlienReplicaOwnerActorPhase(actor.body);
    const auto blocked=AlienReplicaOwnerSourceRead(Host,actor);
    assert(blocked.phaseVisits==1&&blocked.phaseMs==testNow&&blocked.phaseIdentity&&blocked.body==actor.body);
    assert(blocked.mode==3&&blocked.requestCount[0]==1&&blocked.firstRequestType[0]==1&&!blocked.ordinary);
    assert(!std::strcmp(blocked.phaseReason,"native_source_mode_not_ordinary"));
    assert(!AlienReplicaOwnerOwns(actor.body)&&!AlienReplicaOwnerIdleOverride(P(debugNode),actor.body));
    assert(AlienReplicaOwnerRequestAllowed(P(request))); // Native live traversal keeps its own submission.
    assert(!AlienReplicaOwnerSourceRead(Host,actor).held&&Word(P(request)+0x10)==1);
    // Ending native traversal is represented by actual request retirement,
    // never by the admission code changing its state or beginning timestamp.
    W(actor.body,0x2CF0,1);Queue(9);traversalIdle=false;AlienReplicaOwnerActorPhase(actor.body);assert(!owner.stats.registered);
    traversalIdle=true;const auto visits=AlienReplicaOwnerSourceRead(Host,actor).phaseVisits;
    AlienReplicaOwnerActorPhase(P(player));assert(!owner.stats.registered&&AlienReplicaOwnerSourceRead(Host,actor).phaseVisits==visits);
    assert(!AlienReplicaOwnerIdleOverride(P(debugNode),actor.body)); // Predicate cannot adopt this reservation.
    AlienReplicaOwnerActorPhase(actor.body);assert(owner.stats.registered&&AlienReplicaOwnerOwns(actor.body));
    assert(!AlienReplicaOwnerSourceRead(Host,actor).ready&&Word(P(request)+0x10)==9);
    assert(AlienReplicaOwnerIdleOverride(P(debugNode),actor.body));Unqueue();
    assert(AlienReplicaOwnerSourceRead(Host,actor).ready);
    npc_position::Epoch epoch{10,11,testGeneration,testGeneration};assert(AlienReplicaOwnerBootstrapBind(Host,epoch,testGeneration));
    assert(!AlienReplicaOwnerBootstrapRelease(Host,epoch,testGeneration)); // Enrollment is part of commit.
    pairEnroll=false;assert(!AlienReplicaOwnerSourceEnroll(Host,actor)&&!sourceAdmission.enrolled);
    assert(owner.stats.registered);pairEnroll=true;assert(AlienReplicaOwnerSourceEnroll(Host,actor));
    assert(traversalEnrollCalls==2&&pairEnrollCalls==2&&sourceAdmission.enrolled);
    assert(AlienReplicaOwnerBootstrapRelease(Host,epoch,testGeneration));assert(!owner.stats.registered&&!sourceAdmission.host);
}
void ExactRollback(){
    using namespace aimp;
    auto actor=Setup();Reserve(actor);assert(AlienReplicaOwnerBootstrapCancel(Host,actor.generation));
    assert(!primed.authority&&!sourceAdmission.host&&!owner.stats.registered&&!traversalEnrollCalls);
    actor=Setup();Reserve(actor);Ready(actor);const auto before=Word(actor.body+0x2CF0);
    assert(AlienReplicaOwnerBootstrapCancel(Host,actor.generation));assert(!owner.stats.registered&&!primed.authority&&Word(actor.body+0x2CF0)==before);
    actor=Setup();Reserve(actor);testNow+=SourceAdmissionMs;assert(AlienReplicaOwnerSourceRead(Host,actor).failed);
    AlienReplicaOwnerActorPhase(actor.body);assert(!owner.stats.registered);AlienReplicaOwnerSourceAbort(Host);
    actor=Setup();Reserve(actor);Ready(actor);W(actor.body,0x50,43);
    assert(AlienReplicaOwnerSourceRead(Host,actor).failed);AlienReplicaOwnerSourceAbort(Host);assert(Word(actor.body+0x50)==43&&!owner.stats.registered);
    actor=Setup();Reserve(actor);Ready(actor);++owner.serial;const auto replacementSerial=owner.serial;
    assert(AlienReplicaOwnerSourceRead(Host,actor).failed);assert(!AlienReplicaOwnerBootstrapCancel(Host,actor.generation));AlienReplicaOwnerSourceAbort(Host);
    assert(owner.stats.registered&&owner.serial==replacementSerial); // Never revoke another owner.
    actor=Setup();Reserve(actor);hidingOwned=true;AlienReplicaOwnerActorPhase(actor.body);assert(!owner.stats.registered);
    hidingOwned=false;pairOwned=true;AlienReplicaOwnerActorPhase(actor.body);assert(!owner.stats.registered);
    pairOwned=false;W(P(pairAction),0,uint32_t(base+0xEAE5D0));W(actor.body,0x36C,uint32_t(P(pairAction)));
    AlienReplicaOwnerActorPhase(actor.body);assert(!owner.stats.registered); // Alien attacker may have no paired byte.
    const auto paired=AlienReplicaOwnerSourceRead(Host,actor);assert(paired.actionVtableRva==0xEAE5D0&&!paired.ordinary&&paired.phaseIdentity);
    W(actor.body,0x36C,0);Ready(actor);++testGeneration;assert(AlienReplicaOwnerSourceRead(Host,actor).failed);AlienReplicaOwnerSourceAbort(Host);
}
void AuthoredAnimationRequestAuthority(){
    using namespace aimp;const auto actor=Setup();Reserve(actor);Ready(actor);
    const npc_position::Epoch epoch{10,11,testGeneration,testGeneration};
    assert(AlienReplicaOwnerBootstrapBind(Host,epoch,testGeneration));
    const auto binding=owner.binding;
    memset(request,0,sizeof(request));W(P(request),0,uint32_t(base+0xEB198C));
    W(P(request),0x10,5);W(P(request),0x14,uint32_t(actor.body+0x2CD0));
    W(P(request),0x1C,18);request[0x18]=request[0x22]=1;
    assert(!AlienReplicaOwnerRequestAllowed(P(request)));
    {
        AlienReplicaRequestPermit permit(binding,P(request));assert(permit.Active());
        assert(AlienReplicaOwnerRequestAllowed(P(request))&&ownRequest==P(request));
        for(const auto selector:{18u,75u,76u}){
            W(P(request),0x1C,selector);request[0x21]=selector==76;
            assert(AlienReplicaOwnerRequestAllowed(P(request)));
        }
        W(P(request),0x1C,18);request[0x21]=0;
        for(unsigned offset=0x20;offset<=0x22;++offset){
            request[offset]^=1;assert(!AlienReplicaOwnerRequestAllowed(P(request)));request[offset]^=1;
        }
        W(P(request),0x1C,19);assert(!AlienReplicaOwnerRequestAllowed(P(request)));W(P(request),0x1C,18);
        const auto original=requestPermit;requestPermit.request+=4;
        assert(!AlienReplicaOwnerRequestAllowed(P(request)));requestPermit=original;
        ++requestPermit.serial;assert(!AlienReplicaOwnerRequestAllowed(P(request)));requestPermit=original;
        owner.stats.failed=true;assert(!AlienReplicaOwnerRequestAllowed(P(request)));owner.stats.failed=false;
    }
    assert(!AlienReplicaOwnerRequestAllowed(P(request)));
    AlienReplicaOwnerForgetRequest(actor.body,P(request));assert(!ownRequest);
    assert(AlienReplicaOwnerBootstrapCancel(Host,actor.generation));
}
}
DWORD SourceTestNow(){return testNow;}
namespace aimp {
uint32_t CharacterSpawnGeneration(){return testGeneration;}
bool NpcPositionScopeMatches(){return true;}
bool HookFunction(void*,void*,void**){assert(false&&"No native hook installation in fixture");return false;}
bool PlayerHidingKillNativeOwns(const NpcPositionActor&){return hidingOwned;}
bool PlayerHidingKillNativeControlAllowed(uintptr_t){return false;}
bool NpcPairedNativeOwned(const NpcPositionActor&,uint64_t){return pairOwned;}
bool NpcPairedNativeEnrollSourceAlien(const NpcPositionActor&){++pairEnrollCalls;return pairEnroll;}
bool AlienTraversalNativeSourceIdle(const NpcPositionActor&){return traversalIdle;}
bool AlienTraversalNativeEnrollSource(const NpcPositionActor&){++traversalEnrollCalls;return traversalEnroll;}
bool AlienRelocationNativeEnrollSource(const NpcPositionActor&){return true;}
bool FullPlayerTraversalDropsEvent(const uint32_t*,uint32_t){return false;}
uint32_t VentAmbushEvent(const uint32_t*,uint32_t type){return type;}
bool StoryTriggersAllowEvent(uintptr_t,const uint32_t*,const uint32_t*,uint32_t,uint32_t,uint32_t,uintptr_t,uint32_t*){return true;}
void StoryTriggersSetEventHook(bool){}
}
int main(){
    static_assert(sizeof(void*)==4,"Native pointer graph fixture requires x86");
    NaturalActionBarrier();ExactRollback();AuthoredAnimationRequestAuthority();
    DeleteCriticalSection(reinterpret_cast<CRITICAL_SECTION*>(aimp::base+0x134EF48));
    VirtualFree(reinterpret_cast<void*>(aimp::base),0,MEM_RELEASE);
    std::puts("Alien source admission: actor-phase hold, natural-action barrier, exact rollback and guarded enrollment PASS (native memory doubles)");
}
