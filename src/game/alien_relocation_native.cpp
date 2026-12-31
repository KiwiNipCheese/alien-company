#include "game/alien_relocation_native.h"
#include "game/alien_replica_owner.h"
#include "game/alien_replica_native.h"
#include "game/character_spawn.h"
#include "core/hooks.h"
#include <windows.h>
#include <intrin.h>
#include <array>

namespace aimp {namespace {
uintptr_t image=0;bool installed=false,attempted=false;
SRWLOCK sourceLock=SRWLOCK_INIT;
using Transform=void(__thiscall*)(void*,const float*,float,uint32_t);
using SetTransform=void(__thiscall*)(void*,const float*,float,uint32_t,uint32_t);
using ControllerReset=void(__thiscall*)(void*,uintptr_t,uintptr_t,uintptr_t);
Transform transform=nullptr,forced=nullptr;SetTransform setTransform=nullptr;ControllerReset controllerReset=nullptr;
struct Origin {uintptr_t body=0;alien_relocation::Producer producer=alien_relocation::Producer::Transform;bool explicitCall=false;};
thread_local Origin origin;
struct IdentityPin {uint32_t leaf=0,parent=0,profile=0,link=0,wrapper=0;};
struct Source {
    NpcPositionActor actor;
    IdentityPin pin;
    alien_relocation::Event pending,completed,queue[16]{};
    unsigned count=0;bool failed=false;
};
Source source,history[4];bool overflow=false;uint64_t nextRevision=0;
bool Copy(uintptr_t at,void* out,size_t size){if(!at)return false;__try{memcpy(out,reinterpret_cast<void*>(at),size);return true;}__except(EXCEPTION_EXECUTE_HANDLER){return false;}}
uint32_t Word(uintptr_t at){uint32_t v=0;Copy(at,&v,4);return v;}
bool Same(const NpcPositionActor& a,const NpcPositionActor& b){return a.body==b.body&&a.id==b.id&&a.generation==b.generation&&
    a.entry==b.entry&&a.physical==b.physical&&npc_position::SamePath(a.path,b.path);}
bool Identity(const NpcPositionActor& a){return a.body&&a.generation==CharacterSpawnGeneration()&&Word(a.body+0x50)==a.id&&
    Word(a.body)==image+0xEF5D80&&Word(a.entry)==a.body&&Word(Word(a.entry+12)+16)==a.physical&&
    Word(a.physical)==image+0x1013974&&Word(Word(a.body+0x64)+4)==1;}
IdentityPin Pin(const NpcPositionActor& a){return {Word(a.body+0x54),Word(a.body+0x58),Word(a.body+0x64),Word(a.body+0x7C8),Word(a.entry+12)};}
bool Pinned(const NpcPositionActor& a,const IdentityPin& p){return p.leaf&&p.parent&&p.profile&&p.link&&p.wrapper&&Identity(a)&&
    Word(a.body+0x54)==p.leaf&&Word(a.body+0x58)==p.parent&&Word(a.body+0x64)==p.profile&&
    Word(a.body+0x7C8)==p.link&&Word(a.entry+12)==p.wrapper;}
Source* Find(const NpcPositionActor& a){if(Same(source.actor,a))return &source;for(auto& s:history)if(Same(s.actor,a))return &s;return nullptr;}
void Archive(){
    if(source.actor.body&&(source.count||source.pending.revision||source.failed)){
        bool kept=false;for(auto& s:history)if(!s.actor.body){s=source;if(s.pending.revision)s.failed=true;kept=true;break;}if(!kept)overflow=true;
    }source={};
}
bool CaptureExact(uintptr_t body,NpcPositionActor& actor){return installed&&!AlienReplicaOwnerOwns(body)&&
    AlienReplicaOwnerCapture(actor)&&actor.body==body&&Identity(actor)&&actor.health&&!actor.paired&&
    npc_position::Distance(actor.root,actor.physics)<=.10f;}
uint64_t BeginTransform(const NpcPositionActor& actor,const float* target,float yaw,alien_relocation::Producer producer){
    alien_relocation::Event event;event.beganMs=event.sourceMs=GetTickCount();event.producer=producer;
    memcpy(event.origin,actor.physics,12);if(!Copy(reinterpret_cast<uintptr_t>(target),event.target,12))return 0;
    event.yawValid=std::isfinite(yaw);event.yaw=event.yawValid?std::remainder(yaw,6.283185307f):0;
    const auto pin=Pin(actor);
    AcquireSRWLockExclusive(&sourceLock);
    if(source.actor.body&&!Same(source.actor,actor))Archive();source.actor=actor;
    event.revision=++nextRevision;
    if(!nextRevision||source.failed||source.pending.revision||!Pinned(actor,pin)||!alien_relocation::Valid(event)){source.failed=true;ReleaseSRWLockExclusive(&sourceLock);return 0;}
    source.pin=pin;source.pending=event;ReleaseSRWLockExclusive(&sourceLock);return event.revision;
}
void TransformReturned(const NpcPositionActor& actor,uint64_t revision){
    float actual[3]{},yaw=0;uint8_t needsReset=1;
    const bool valid=Identity(actor)&&Copy(actor.body+0x70,actual,12)&&Copy(actor.body+0x174,&yaw,4)&&
        Copy(actor.body+0x2FA,&needsReset,1)&&!needsReset;
    AcquireSRWLockExclusive(&sourceLock);auto* s=Find(actor);
    if(s&&s->pending.revision==revision&&(!valid||!Pinned(actor,s->pin)||npc_position::Distance(actual,s->pending.target)>.001f||
       (s->pending.yawValid&&(!std::isfinite(yaw)||std::fabs(std::remainder(yaw-s->pending.yaw,6.283185307f))>.001f))))s->failed=true;
    ReleaseSRWLockExclusive(&sourceLock);
}
bool ExplicitCaller(uintptr_t caller){
    // Both normal 3C67B0 transform dispatches are locomotion, not teleport
    // commands. Construction is admitted by the separate lifecycle channel.
    return caller!=image+0x3C69B9&&caller!=image+0x3C70DC&&caller!=image+0x3CC856&&caller!=image+0x3CC864;
}
void __fastcall TransformHook(void* body,void*,const float* target,float yaw,uint32_t flags){
    const auto previous=origin;origin={reinterpret_cast<uintptr_t>(body),alien_relocation::Producer::Transform,ExplicitCaller(reinterpret_cast<uintptr_t>(_ReturnAddress()))};
    transform(body,target,yaw,flags);origin=previous;
}
void __fastcall ForcedHook(void* body,void*,const float* target,float yaw,uint32_t flags){
    const auto previous=origin;origin={reinterpret_cast<uintptr_t>(body),alien_relocation::Producer::Forced,ExplicitCaller(reinterpret_cast<uintptr_t>(_ReturnAddress()))};
    forced(body,target,yaw,flags);origin=previous;
}
void __fastcall SetTransformHook(void* self,void*,const float* target,float yaw,uint32_t flags,uint32_t force){
    const auto body=reinterpret_cast<uintptr_t>(self),caller=reinterpret_cast<uintptr_t>(_ReturnAddress());
    const bool parent=origin.body==body&&origin.explicitCall&&((caller==image+0x3C63A0&&origin.producer==alien_relocation::Producer::Transform)||
        (caller==image+0x3C6420&&origin.producer==alien_relocation::Producer::Forced));
    const bool selector=caller==image+0x3C673D;
    NpcPositionActor actor;const bool capture=(parent||selector)&&CaptureExact(body,actor);
    const auto revision=capture?BeginTransform(actor,target,yaw,selector?alien_relocation::Producer::Selector:origin.producer):0;
    setTransform(self,target,yaw,flags,force); // Original native operation, once.
    if(revision)TransformReturned(actor,revision);
}
struct ResetTicket {NpcPositionActor actor;alien_relocation::Event event;IdentityPin pin;};
ResetTicket ResetEntry(uintptr_t entry){ResetTicket ticket;
    AcquireSRWLockShared(&sourceLock);
    if(source.actor.entry==entry&&source.pending.revision){ticket.actor=source.actor;ticket.event=source.pending;ticket.pin=source.pin;}
    ReleaseSRWLockShared(&sourceLock);return ticket;
}
void ResetReturned(const ResetTicket& ticket){
    const auto& actor=ticket.actor;auto event=ticket.event;if(!event.revision)return;
    // 3F6CB0 executes native3ECCA0 and its own initialization move. Read BOTH
    // roots after its return; dispatch alone is not a relocation receipt.
    float root[3]{},physics[3]{};
    NpcPositionActor current;
    // The fresh owner capture re-resolves the authored path/cache/registry;
    // retained body fingerprints prevent an equal numeric ID from rebinding.
    // Never acquire its CATHODE/owner fences while holding sourceLock.
    const auto now=GetTickCount();const bool valid=Pinned(actor,ticket.pin)&&!AlienReplicaOwnerOwns(actor.body)&&
        AlienReplicaOwnerCapture(current)&&Same(actor,current)&&Pinned(actor,ticket.pin)&&
        Copy(actor.body+0x70,root,12)&&Copy(actor.physical+0x120,physics,12)&&
        npc_position::ValidVector(root)&&npc_position::ValidVector(physics)&&
        npc_position::Distance(root,event.target)<=.10f&&npc_position::Distance(root,physics)<=.10f&&uint32_t(now-event.beganMs)<=250;
    bool published=false;AcquireSRWLockExclusive(&sourceLock);auto* s=Find(actor);
    if(s&&s->pending.revision==event.revision){
        if(!valid||s->failed||s->count==std::size(s->queue))s->failed=true;
        else {event.sourceMs=now;s->queue[s->count++]=event;s->completed=event;s->pending={};published=true;}
    }ReleaseSRWLockExclusive(&sourceLock);
    if(published)AlienReplicaNativeSourceRelocated(current);
}
void __fastcall ControllerResetHook(void* entry,void*,uintptr_t target,uintptr_t dt,uintptr_t context){
    // Pin the pending revision before the original call: an enrollment/reset
    // racing its callbacks cannot apply this return to a later transaction.
    const auto ticket=ResetEntry(reinterpret_cast<uintptr_t>(entry));
    controllerReset(entry,target,dt,context);ResetReturned(ticket);
}
}
bool AlienRelocationNativeInstall(uintptr_t base){
    if(attempted)return installed&&base==image;attempted=true;image=base;if(!image)return false;
    const uint8_t wrapper[]={0x53,0x8B,0x5C,0x24,0x08,0x55};
    const uint8_t setter[]={0x55,0x8B,0xEC,0x83,0xE4,0xF0,0x0F,0x57,0xC9};
    const uint8_t reset[]={0x55,0x8B,0xEC,0x83,0xE4,0xF0,0x83,0xEC,0x28};
    auto matches=[](uintptr_t rva,const uint8_t* bytes,size_t size){uint8_t actual[16]{};return Copy(image+rva,actual,size)&&!memcmp(actual,bytes,size);};
    if(!matches(0x3C6330,wrapper,sizeof(wrapper))||!matches(0x3C63B0,wrapper,sizeof(wrapper))||
       !matches(0x3C2710,setter,sizeof(setter))||!matches(0x3F6CB0,reset,sizeof(reset)))return false;
    installed=HookFunction(reinterpret_cast<void*>(image+0x3C6330),reinterpret_cast<void*>(&TransformHook),reinterpret_cast<void**>(&transform))&&
        HookFunction(reinterpret_cast<void*>(image+0x3C63B0),reinterpret_cast<void*>(&ForcedHook),reinterpret_cast<void**>(&forced))&&
        HookFunction(reinterpret_cast<void*>(image+0x3C2710),reinterpret_cast<void*>(&SetTransformHook),reinterpret_cast<void**>(&setTransform))&&
        HookFunction(reinterpret_cast<void*>(image+0x3F6CB0),reinterpret_cast<void*>(&ControllerResetHook),reinterpret_cast<void**>(&controllerReset));
    return installed;
}
bool AlienRelocationNativeAvailable(){return installed;}
bool AlienRelocationNativeCapture(const NpcPositionActor& actor,alien_relocation::Event& out){out={};AcquireSRWLockShared(&sourceLock);
    const auto* s=Find(actor);const bool valid=installed&&!overflow&&s&&!s->failed&&s->count;if(valid)out=s->queue[0];ReleaseSRWLockShared(&sourceLock);return valid;}
void AlienRelocationNativeCaptured(const NpcPositionActor& actor,uint64_t revision){AcquireSRWLockExclusive(&sourceLock);auto* s=Find(actor);
    if(s&&s->count&&s->queue[0].revision==revision){for(unsigned i=1;i<s->count;++i)s->queue[i-1]=s->queue[i];--s->count;
        if(s!=&source&&!s->count&&!s->pending.revision&&!s->failed)*s={};}ReleaseSRWLockExclusive(&sourceLock);}
bool AlienRelocationNativeSourceFailed(const NpcPositionActor& actor){AcquireSRWLockShared(&sourceLock);const auto* s=Find(actor);
    const bool failed=overflow||(s&&(s->failed||(s->pending.revision&&(!Identity(s->actor)||uint32_t(GetTickCount()-s->pending.beganMs)>250))));
    ReleaseSRWLockShared(&sourceLock);return failed;}
bool AlienRelocationNativeSourceBarrier(const NpcPositionActor& actor,uint32_t sampleMs,uint64_t& revision){
    revision=0;AcquireSRWLockShared(&sourceLock);const auto* s=Find(actor);
    bool valid=installed&&!overflow&&Identity(actor);
    // A changed path/entry on the same native body cannot fall back to the
    // no-event case and shed a dependency established for that incarnation.
    if(!s&&source.actor.body==actor.body)valid=false;
    if(valid&&s){
        valid=!s->failed&&Pinned(actor,s->pin);
        if(valid&&s->pending.revision){
            valid=uint32_t(GetTickCount()-s->pending.beganMs)<=250&&int32_t(sampleMs-s->pending.beganMs)<0;
        }
        if(valid&&s->completed.revision){
            const auto& e=s->completed;
            // Even after native completion, a pose sampled in the middle of
            // its transform/reset has no coherent physical source baseline.
            valid=!(int32_t(sampleMs-e.beganMs)>=0&&int32_t(sampleMs-e.sourceMs)<0);
            if(valid)revision=e.revision;
        }
    }
    ReleaseSRWLockShared(&sourceLock);return valid;
}
bool AlienRelocationNativeSourceIdle(const NpcPositionActor& actor){AcquireSRWLockShared(&sourceLock);const auto* s=Find(actor);
    const bool idle=installed&&!overflow&&(!s||(!s->failed&&!s->pending.revision&&!s->count));ReleaseSRWLockShared(&sourceLock);return idle;}
bool AlienRelocationNativeEnrollSource(const NpcPositionActor& actor){AcquireSRWLockExclusive(&sourceLock);auto* s=Find(actor);
    const bool valid=installed&&!overflow&&(!s||(!s->failed&&!s->pending.revision));if(valid&&s)*s={};ReleaseSRWLockExclusive(&sourceLock);return valid;}
void AlienRelocationNativeClearSource(){AcquireSRWLockExclusive(&sourceLock);source={};for(auto& s:history)s={};overflow=false;ReleaseSRWLockExclusive(&sourceLock);}
}
