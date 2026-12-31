// The remote copy's private CATHODE Character identity (full_player_identity.h).
#include "game/fresh_checkpoint.h"
#include "game/full_player_identity.h"
#include "game/private_hiding_graph.h"
#include "game/full_player_copy.h"
#include "game/character_spawn.h"
#include "game/npc_position_native.h"
#include "game/active_level.h"
#include "core/log.h"
#include "core/config.h"
#include "core/twin.h"
#include <windows.h>
#include <cstdio>
#include <cstring>

namespace aimp { namespace {
namespace fi=full_player_identity;
// The active level's identity composite (generated per level: src/game/levels/*.inc identityComposite /
// identityCharacter, tools/level-manifest emit_cpp.py choose_identity). In TECH_COMMS (and SCI_HUB,
// ENG_REACTORCORE, HAB_SHOPPINGCENTRE) it is Archetypes\Cutscene_Actors\Ripley_3P_v4 8585AE74 and its
// Character PlayerCharacter1_1 5EA80A72 (character_type THE_PLAYER, attribute_set CUTSCENE; no level
// instance at CHSV01, its only authored uses are Cutscene_15's two Ripley actors; six nodes: VariableBool,
// LogicGate, CHR_DeathMonitor, CHR_SetDebugDisplayName, Character, TriggerBindCharacter). A level without
// one (TECH_HUB, SCI_HOSPITALUPPER: only SpawnPositionSelect's is_player Character) fails the request at
// once: the copy keeps its synthetic pair (concealment-only hiding), as when the factory found no composite.
uint32_t IdentityComposite=0,IdentityCharacter=0;
const char* LevelIdentity(uint32_t& composite,uint32_t& character){
    const auto& m=active_level::Manifest();composite=m.identityComposite;character=m.identityCharacter;
    if(twin::Active()&&!Config::Get().debugCopyIdentity)composite=character=0;       // [debug] copy_identity = 0: a level without one
    return composite&&character?nullptr:"identity_no_level_composite";
}
// Character constructor state 6: no request, no body. Native despawn leaves 5.
constexpr uint32_t BodylessConstructed=6,Despawned=5;
uintptr_t image=0;bool attempted=false,installed=false;
SRWLOCK lock=SRWLOCK_INIT;
fi::Shared shared;bool teardown=false;
uint32_t sharedPair[2]{};
// Native state: frame pass only (CATHODE section).
private_hiding_graph::Lease lease;
uintptr_t allocation=0,entity=0,boundBody=0;uint32_t boundId=0,pair[2]{},generation=0,verifiedAt=0;
bool referencesReleased=false;
FullPlayerIdentitySnapshot status;
bool Copy(uintptr_t p,void* o,size_t n){if(!p)return false;__try{std::memcpy(o,reinterpret_cast<void*>(p),n);return true;}
    __except(EXCEPTION_EXECUTE_HANDLER){return false;}}
bool Read(uintptr_t p,uint32_t* v){return p&&Copy(p,v,4);}
uint32_t Word(uintptr_t p){uint32_t v=0;Read(p,&v);return v;}
bool Put(uintptr_t p,uint32_t v){if(!p)return false;__try{std::memcpy(reinterpret_cast<void*>(p),&v,4);return true;}
    __except(EXCEPTION_EXECUTE_HANDLER){return false;}}
struct Execution {CRITICAL_SECTION* section=nullptr;Execution(){if(!image)return;const auto m=Word(image+0x134EF40);if(!m)return;
    auto* c=reinterpret_cast<CRITICAL_SECTION*>(image+0x134EF48);EnterCriticalSection(c);
    if(Word(image+0x134EF40)!=m){LeaveCriticalSection(c);return;}section=c;}~Execution(){if(section)LeaveCriticalSection(section);}};
using Assign=void*(__thiscall*)(void*,const void*);
void Release(uintptr_t& h){if(!h)return;const uintptr_t zero=0;reinterpret_cast<Assign>(image+0x673C0)(&h,&zero);}
uintptr_t Entity(uintptr_t handle){return handle?Word(handle+12):0;}
void Publish(fi::State state,const char* reason){AcquireSRWLockExclusive(&lock);shared.state=state;shared.reason=reason;
    if(state==fi::State::Ready){sharedPair[0]=pair[0];sharedPair[1]=pair[1];}ReleaseSRWLockExclusive(&lock);
    status.state=state;status.reason=reason;}
// Native readback of the identity: 5236A0 resolves the pair to our allocation,
// LOGIC_CHARACTER 4B4810 and CHARACTER 4B4760 map it to `body`.
void Verify(const uint32_t key[2],uintptr_t body){
    status.resolves=status.logical=status.character=false;
    uintptr_t handle=0;using Resolve=uintptr_t*(__thiscall*)(void*,uintptr_t*,const void*);
    reinterpret_cast<Resolve>(image+0x5236A0)(reinterpret_cast<void*>(Word(image+0x134EF40)),&handle,key);
    status.resolves=handle&&handle==allocation;
    if(status.resolves&&body){using Body=uintptr_t(__cdecl*)(void*);
        status.logical=reinterpret_cast<Body>(image+0x4B4810)(&handle)==body;
        status.character=reinterpret_cast<Body>(image+0x4B4760)(&handle)==body;}
    Release(handle);
}
bool CharacterIntact(){return entity&&Entity(allocation)==entity&&Word(entity)==image+0xDD08D8&&Word(entity+12)==IdentityCharacter;}
const char* Create(){
    if(const char* missing=LevelIdentity(IdentityComposite,IdentityCharacter))return missing;
    lease.ownerBody=npc_position_native::NativePlayer(image,Read);lease.ownerId=Word(lease.ownerBody+0x50);
    if(!lease.ownerBody||!lease.ownerId)return "identity_local_player_missing";
    if(!private_hiding_graph::Create(lease,image,generation,Read,IdentityComposite))
        return lease.reason&&std::strcmp(lease.reason,"not_created")?lease.reason:"identity_temporary_factory_failed";
    status.temporary=lease.temporary;
    using Find=uintptr_t*(__thiscall*)(void*,uintptr_t*,const uint32_t*);const uint32_t id=IdentityCharacter;
    reinterpret_cast<Find>(image+0x561EF0)(reinterpret_cast<void*>(Entity(lease.composite)),&allocation,&id);
    entity=Entity(allocation);
    if(!CharacterIntact()||Word(entity+8)!=lease.composite)return "identity_character_missing";
    // Interface 21DC10 (vt+6C) -> entity+14 (DD0540), whose body getters 92930/92920 read 91DE0.
    if(Word(entity+0x14)!=image+0xDD0540)return "identity_character_interface_changed";
    if(Word(entity+0xF0)!=BodylessConstructed||Word(entity+0xD4)||Word(entity+0xE4)||Word(entity+0xE8))return "identity_character_not_bodyless";
    uint32_t key[2]{};using Pair=uint32_t*(__thiscall*)(void*,uint32_t*);
    reinterpret_cast<Pair>(image+0x4C3360)(reinterpret_cast<void*>(entity),key);
    if(key[0]!=IdentityCharacter||!key[1])return "identity_pair_invalid";
    pair[0]=key[0];pair[1]=key[1];Verify(pair,0);
    if(!status.resolves)return "identity_pair_does_not_resolve";
    status.entity=entity;status.allocation=allocation;status.pair[0]=pair[0];status.pair[1]=pair[1];
    status.entityState=Word(entity+0xF0);++status.created;
    AIMP_INFO("full-player identity: private Character %08X (composite %08X, %s) temporary=%08X entity=%08X pair=%08X/%08X state=%u generation=%u",
        IdentityCharacter,IdentityComposite,active_level::Manifest().level,unsigned(lease.temporary),unsigned(entity),pair[0],pair[1],status.entityState,generation);
    return nullptr;
}
// The two stores of the engine's spawn completion (D5E00 at D5F4E/D5F5E).
bool Bind(uintptr_t body){
    const auto id=Word(body+0x50);if(!id||!CharacterIntact()||Word(entity+0xE4)||Word(entity+0xE8))return false;
    const auto state=Word(entity+0xF0);if(state!=BodylessConstructed&&state!=Despawned)return false;
    if(!Put(entity+0xE4,uint32_t(body))||!Put(entity+0xE8,id))return false;
    boundBody=body;boundId=id;const uint32_t key[2]={Word(body+0x54),Word(body+0x58)};Verify(key,body);
    if(status.resolves&&status.logical&&status.character)return true;
    Put(entity+0xE4,0);Put(entity+0xE8,0);boundBody=0;boundId=0;return false;
}
void Unbind(){
    if(CharacterIntact()&&Word(entity+0xE4)==boundBody&&Word(entity+0xE8)==boundId){Put(entity+0xE4,0);Put(entity+0xE8,0);}
    AIMP_INFO("full-player identity: released body=%08X id=%u (entity %08X state %u)",unsigned(boundBody),boundId,unsigned(entity),Word(entity+0xF0));
    boundBody=0;boundId=0;status.body=0;status.bodyId=0;status.logical=status.character=false;++status.unbound;
}
void RetireStep(){
    if(!referencesReleased){Release(allocation);entity=0;
        if(lease.attempted&&!private_hiding_graph::PrepareRetirement(lease,image,generation)){
            Publish(fi::State::Failed,private_hiding_graph::Read(lease).reason);return;}
        referencesReleased=true;}
    const auto result=private_hiding_graph::Retire(lease,image,generation);
    if(result==private_hiding_graph::Retirement::Refused){Publish(fi::State::Failed,private_hiding_graph::Read(lease).reason);return;}
    if(result==private_hiding_graph::Retirement::Ready){++status.retired;status.entity=status.allocation=status.temporary=0;
        AIMP_INFO("full-player identity: private Character retired (generation %u)",generation);Publish(fi::State::Retired,"identity_retired");}
}
}

void FullPlayerIdentityInstall(uintptr_t base){
    if(attempted)return;attempted=true;image=base;
    auto sig=[](uintptr_t rva,const char* bytes,size_t n){char got[16]{};return Copy(image+rva,got,n)&&!std::memcmp(got,bytes,n);};
    // 4C3360 entity pair, 561EF0 composite child, body adapters 4B4810/4B4760,
    // getter 91DE0 (+E4/+E8 reads) and the completion stores D5E00 mirrors.
    installed=sig(0x4C3360,"\x55\x8B\xEC\x51\x56\x8B\xF1",7)&&sig(0x561EF0,"\x55\x8B\xEC\x51\x53\x8B\x5D\x0C",8)&&
        sig(0x4B4810,"\x55\x8B\xEC\x6A\xFF\x68",6)&&sig(0x4B4760,"\x55\x8B\xEC\x6A\xFF\x68",6)&&sig(0x5236A0,"\x55\x8B\xEC",3)&&
        sig(0x91E03,"\x8B\x86\xE4\x00\x00\x00",6)&&sig(0x91E28,"\x8B\x8E\xE8\x00\x00\x00",6)&&
        sig(0xD5F4E,"\x89\xB5\xE4\x00\x00\x00",6)&&sig(0xD5F5E,"\x89\x8D\xE8\x00\x00\x00",6)&&
        sig(0x21DC10,"\x85\xC9\x74\x04\x8D\x41\x14\xC3",8)&&Word(image+0xDD08D8+0x6C)==image+0x21DC10&&
        Word(image+0xDD0540+0xB8)==image+0x92930&&Word(image+0xDD0540+0xB0)==image+0x92920;
    status.installed=installed;
    if(!installed)AIMP_WARN("full-player identity: executable contract mismatch; the copy keeps its synthetic pair (concealment-only hiding)");
}
bool FullPlayerIdentityRequest(uint32_t gen){
    if(!installed)return true;
    uint32_t composite=0,character=0;const char* missing=LevelIdentity(composite,character);
    AcquireSRWLockExclusive(&lock);
    // No identity composite in this level's archive: definitively unavailable, without a native pass.
    if(missing&&gen&&(shared.state==fi::State::Idle||shared.state==fi::State::Retired||shared.state==fi::State::Failed)){
        const bool logged=shared.state==fi::State::Failed&&shared.generation==gen&&shared.reason==missing;
        shared.state=fi::State::Failed;shared.generation=gen;shared.reason=missing;ReleaseSRWLockExclusive(&lock);
        if(!logged)AIMP_WARN("full-player identity: %s (%s has no bodyless THE_PLAYER composite); the copy is built with its synthetic pair",
            missing,active_level::Manifest().level);
        return true;
    }
    const auto before=shared.state;const bool resolved=fi::Request(shared,gen,GetTickCount());
    const auto after=shared.state;const char* why=shared.reason;
    if(after==fi::State::Requested&&before!=fi::State::Requested)teardown=false;
    ReleaseSRWLockExclusive(&lock);
    if(after==fi::State::Failed&&before!=fi::State::Failed)AIMP_WARN("full-player identity: %s; the copy is built with its synthetic pair",why);
    return resolved;
}
bool FullPlayerIdentityPair(uint32_t gen,uint32_t out[2]){
    AcquireSRWLockShared(&lock);const bool ok=fi::PairAvailable(shared,gen);if(ok){out[0]=sharedPair[0];out[1]=sharedPair[1];}
    ReleaseSRWLockShared(&lock);return ok;
}
void FullPlayerIdentityPhase(uintptr_t base,void* manager,unsigned mode){
    if(!installed||base!=image||mode==1||mode==2)return;Execution e;
    if(!e.section||Word(image+0x134EF40)!=reinterpret_cast<uintptr_t>(manager))return;
    AcquireSRWLockShared(&lock);const auto state=shared.state;const auto gen=shared.generation;const bool clear=teardown;ReleaseSRWLockShared(&lock);
    const auto current=CharacterSpawnGeneration();
    if(state==fi::State::Requested){
        if(gen!=current){Publish(fi::State::Failed,"identity_generation_changed");return;}
        if(lease.retired&&!private_hiding_graph::RearmIfRetired(lease)){Publish(fi::State::Failed,"identity_previous_lease_unreusable");return;}
        if(lease.attempted&&!lease.retired){Publish(fi::State::Failed,"identity_previous_lease_retained");return;}
        generation=gen;referencesReleased=false;boundBody=0;boundId=0;
        if(const char* why=Create()){Release(allocation);entity=0;
            if(lease.attempted&&!lease.failed){Publish(fi::State::Retiring,why);AIMP_WARN("full-player identity: %s; retiring the private temporary",why);}
            else{Publish(fi::State::Failed,why);AIMP_WARN("full-player identity: %s",why);}return;}
        Publish(fi::State::Ready,"identity_ready");return;
    }
    if(state==fi::State::Idle||state==fi::State::Retired||state==fi::State::Failed)return;
    if(generation!=current){Publish(fi::State::Failed,"identity_generation_changed");return;} // A load retires nothing across it.
    FullPlayerNativeContext c;const bool copy=FullPlayerCopyContext(c,false)&&c.generation==generation;
    if(state==fi::State::Ready){
        const auto seen=!copy?fi::Observed::NoCopy:(Word(c.body+0x54)==pair[0]&&Word(c.body+0x58)==pair[1])?fi::Observed::SamePair:fi::Observed::OtherPair;
        const auto next=fi::OnReady(seen,clear);
        if(next==fi::State::Bound){
            if(!Bind(c.body)){Publish(fi::State::Unbinding,"identity_bind_readback_failed");
                AIMP_WARN("full-player identity: bind readback failed body=%08X resolves=%d logical=%d character=%d",unsigned(c.body),status.resolves,status.logical,status.character);return;}
            status.body=boundBody;status.bodyId=boundId;status.entityState=Word(entity+0xF0);++status.bound;
            AIMP_INFO("full-player identity: copy id=%u body=%08X bound to Character %08X (pair %08X/%08X): 5236A0 resolves, LOGIC_CHARACTER and CHARACTER return the copy",
                boundId,unsigned(boundBody),unsigned(entity),pair[0],pair[1]);
            Publish(fi::State::Bound,"identity_bound");return;}
        if(next==fi::State::Retiring)Publish(fi::State::Retiring,seen==fi::Observed::OtherPair?"identity_copy_built_without_pair":"identity_teardown_before_copy");
        return;
    }
    if(state==fi::State::Bound){
        const bool intact=CharacterIntact()&&Word(entity+0xE4)==boundBody&&Word(entity+0xE8)==boundId;
        status.entityState=Word(entity+0xF0);
        if(fi::OnBound(copy&&c.body==boundBody&&Word(boundBody+0x50)==boundId,intact)==fi::State::Bound){
            // Live readback for the twin status, once a second: one pair lookup, two adapters.
            if(GetTickCount()-verifiedAt>=1000){verifiedAt=GetTickCount();
                const uint32_t key[2]={Word(boundBody+0x54),Word(boundBody+0x58)};Verify(key,boundBody);}
            return;}
        Publish(fi::State::Unbinding,intact?"identity_copy_gone":"identity_binding_changed");
    }
    AcquireSRWLockShared(&lock);const auto now=shared.state;ReleaseSRWLockShared(&lock);
    if(now==fi::State::Unbinding){if(boundBody)Unbind();Publish(fi::State::Retiring,"identity_retiring");}
    if(now==fi::State::Unbinding||now==fi::State::Retiring)RetireStep();
}
void FullPlayerIdentityClear(){AcquireSRWLockExclusive(&lock);teardown=true;
    if(shared.state==fi::State::Requested){shared.state=fi::State::Idle;shared.reason="identity_cleared_before_creation";}
    ReleaseSRWLockExclusive(&lock);}
void FullPlayerIdentityForget(bool newWorld){Execution e;if(!e.section)return;
    AcquireSRWLockShared(&lock);const auto was=shared.state;ReleaseSRWLockShared(&lock);
    if(!newWorld&&was!=fi::State::Failed)return;               // still on its ordinary way
    const bool world=lease.attempted&&lease.generation==CharacterSpawnGeneration()&&lease.manager==Word(image+0x134EF40);
    if(newWorld&&world)return;                                 // already the new world's own
    if(lease.attempted&&!lease.retired){
        if(world&&boundBody&&CharacterIntact())Unbind();       // it names a body that is gone
        if(world)Release(allocation);
        if(!private_hiding_graph::Abandon(lease,"copy's Character identity"))return;
    }
    allocation=0;entity=0;boundBody=0;boundId=0;referencesReleased=false;
    if(was!=fi::State::Idle&&was!=fi::State::Retired)Publish(fi::State::Idle,"last_friends_identity_forgotten");
}
bool FullPlayerIdentityBound(uintptr_t body){AcquireSRWLockShared(&lock);const bool bound=shared.state==fi::State::Bound;ReleaseSRWLockShared(&lock);
    return bound&&body&&body==status.body;}
FullPlayerIdentitySnapshot FullPlayerIdentityRead(){Execution e;auto out=status;AcquireSRWLockShared(&lock);out.state=shared.state;out.reason=shared.reason;
    out.generation=shared.generation;ReleaseSRWLockShared(&lock);out.installed=installed;return out;}
std::string FullPlayerIdentityJson(){const auto s=FullPlayerIdentityRead();char out[768];
    uint32_t composite=0,character=0;LevelIdentity(composite,character);
    _snprintf_s(out,sizeof(out),_TRUNCATE,"{\"state\":\"%s\",\"reason\":\"%s\",\"installed\":%s,\"level\":\"%s\",\"levelComposite\":\"%08X\","
        "\"levelCharacter\":\"%08X\",\"generation\":%u,\"pair\":\"%08X:%08X\","
        "\"temporary\":\"%08X\",\"entity\":\"%08X\",\"entityState\":%u,\"body\":\"%08X\",\"bodyId\":%u,\"resolves\":%s,\"logical\":%s,\"character\":%s,"
        "\"created\":%u,\"bound\":%u,\"unbound\":%u,\"retired\":%u}",
        fi::Name(s.state),s.reason?s.reason:"",s.installed?"true":"false",active_level::Manifest().level,composite,character,
        s.generation,s.pair[0],s.pair[1],unsigned(s.temporary),unsigned(s.entity),
        s.entityState,unsigned(s.body),s.bodyId,s.resolves?"true":"false",s.logical?"true":"false",s.character?"true":"false",
        s.created,s.bound,s.unbound,s.retired);
    return out;}
// Frame pass (game/fresh_checkpoint.h): the live private temporary, 0 when none.
uintptr_t FullPlayerIdentityTemporary(){return lease.spawned&&!lease.failed&&!lease.retired?lease.temporary:0;}
}
