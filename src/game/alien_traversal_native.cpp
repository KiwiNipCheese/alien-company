#include "game/alien_traversal_native.h"
#include "game/alien_replica_owner.h"
#include "game/character_spawn.h"
#include "core/hooks.h"
#include <windows.h>
#include <cstring>
#include <iterator>
namespace aimp {namespace {
uintptr_t image=0;bool installed=false,attempted=false;
SRWLOCK sourceLock=SRWLOCK_INIT;
using AuthoredUpdate=uint32_t(__thiscall*)(void*,uintptr_t,uintptr_t,const float*,uint32_t,float,float,uint32_t);
using StateChange=void(__thiscall*)(void*,uintptr_t,uint32_t,uint32_t);
AuthoredUpdate originalUpdate=nullptr;StateChange originalState=nullptr;
struct Source {
    NpcPositionActor actor;uintptr_t context=0,request=0,control=0;
    alien_traversal::Event current,queue[16]{};unsigned count=0;bool failed=false,lost=false,terminalInFlight=false;
};
Source source,history[4];bool historyOverflow=false;uint64_t nextRevision=0;uint32_t nextSequence=0;
bool Copy(uintptr_t at,void* out,size_t bytes){if(!at)return false;__try{memcpy(out,reinterpret_cast<void*>(at),bytes);return true;}__except(EXCEPTION_EXECUTE_HANDLER){return false;}}
uint32_t Word(uintptr_t at){uint32_t v=0;Copy(at,&v,4);return v;}
bool SameActor(const NpcPositionActor& a,const NpcPositionActor& b){return a.body==b.body&&a.id==b.id&&a.generation==b.generation&&a.entry==b.entry&&a.physical==b.physical&&npc_position::SamePath(a.path,b.path);}
bool SourceIdentity(){const auto& a=source.actor;return a.body&&a.generation==CharacterSpawnGeneration()&&Word(a.body+0x50)==a.id&&Word(a.entry)==a.body;}
void Stamp(alien_traversal::Event& e){e.sequence=++nextSequence;if(!e.sequence)e.sequence=++nextSequence;e.sourceMs=GetTickCount();}
void Enqueue(Source& s,const alien_traversal::Event& e){
    if(s.failed)return;
    if(s.count&&e.phase==alien_traversal::Phase::Running&&s.queue[s.count-1].phase==e.phase&&alien_traversal::SameAction(s.queue[s.count-1],e)){
        s.queue[s.count-1]=e;return;
    }
    if(s.count==std::size(s.queue)){s.failed=true;return;}
    s.queue[s.count++]=e;
}
void EndSource(Source& s,alien_traversal::End end){
    if(!s.current.revision||s.current.phase==alien_traversal::Phase::Ended)return;
    s.current.phase=alien_traversal::Phase::Ended;s.current.end=end;s.lost=false;Stamp(s.current);Enqueue(s,s.current);
}
Source* Find(const NpcPositionActor& actor){
    if(SameActor(source.actor,actor))return &source;for(auto& s:history)if(SameActor(s.actor,actor))return &s;return nullptr;
}
void Archive(){
    if(!source.actor.body)return;
    if(source.current.revision&&source.current.phase!=alien_traversal::Phase::Ended)source.lost=true;
    if(source.count||source.failed||source.lost){bool kept=false;for(auto& s:history)if(!s.actor.body){s=source;kept=true;break;}if(!kept)historyOverflow=true;}
    source={};
}
void Observe(uintptr_t node,uintptr_t body,uintptr_t context,uint32_t result){
    if(!installed)return;
    const auto vt=Word(node);if(vt!=image+0xDBC498&&vt!=image+0xDBC8E0)return;
    NpcPositionActor actor;if(!AlienReplicaOwnerCapture(actor)||actor.body!=body||AlienReplicaOwnerOwns(body))return;
    const auto request=Word(context+0x2C),control=Word(context+0x30);
    AcquireSRWLockExclusive(&sourceLock);
    if(source.actor.body&&!SameActor(source.actor,actor))Archive();
    source.actor=actor;
    if(source.failed){ReleaseSRWLockExclusive(&sourceLock);return;}
    const bool shape=request&&control&&request==control+12&&Word(control)==image+0xEC23C0&&Word(control+4)>0&&
        Word(request)==image+0xEB1A70&&Word(request+0x10)==1&&Word(request+0x14)==body+0x2CD0;
    if(!shape){
        // A native terminal callback is preferred. The authored update may
        // clear its context after returning terminal without another visit.
        if(source.context==context&&source.current.revision&&result)EndSource(source,result==1?alien_traversal::End::Completed:alien_traversal::End::Failed);
        ReleaseSRWLockExclusive(&sourceLock);return;
    }
    const auto state=Word(request+0xC);
    if(state!=1&&state!=2){ReleaseSRWLockExclusive(&sourceLock);return;}
    if(source.request!=request||source.control!=control||source.context!=context||source.current.phase==alien_traversal::Phase::Ended){
        if(source.current.revision&&source.current.phase==alien_traversal::Phase::Running){source.failed=true;ReleaseSRWLockExclusive(&sourceLock);return;}
        alien_traversal::Event e;e.revision=++nextRevision;e.variant=vt==image+0xDBC498?alien_traversal::Variant::Back:alien_traversal::Variant::Front;
        e.speed=Word(node+8);e.beganMs=GetTickCount();
        bool valid=Copy(request+0x1C,e.goal,12)&&Copy(body+0x70,e.origin,12)&&
            Word(request+0x78)==(e.variant==alien_traversal::Variant::Back?0u:4u);
        if(e.variant==alien_traversal::Variant::Back)valid=valid&&Copy(request+0x80,e.avoidance,12)&&Copy(request+0x8C,e.parameters,16);
        Stamp(e);valid=valid&&alien_traversal::Valid(e)&&Word(context+0x2C)==request&&Word(context+0x30)==control&&SourceIdentity();
        if(!valid){source.failed=true;ReleaseSRWLockExclusive(&sourceLock);return;}
        source.context=context;source.request=request;source.control=control;source.current=e;Enqueue(source,e);
    }else{
        // Only an actual authored update refreshes this source heartbeat. The
        // immutable request input is retained; no native path memory is copied.
        float goal[3]{};
        if(!Copy(request+0x1C,goal,12)||memcmp(goal,source.current.goal,12)){source.failed=true;ReleaseSRWLockExclusive(&sourceLock);return;}
        if(GetTickCount()!=source.current.sourceMs){Stamp(source.current);Enqueue(source,source.current);}
    }
    ReleaseSRWLockExclusive(&sourceLock);
}
uint32_t __fastcall Update(void* node,void*,uintptr_t body,uintptr_t context,const float* target,uint32_t moving,float radius,float tolerance,uint32_t flags){
    const auto result=originalUpdate(node,body,context,target,moving,radius,tolerance,flags);
    // These exact authored vent nodes always use a stationary endpoint. Other
    // AI path producers and their secondary request handles stay native.
    if(!moving&&!flags)Observe(reinterpret_cast<uintptr_t>(node),body,context,result);
    return result;
}
void __fastcall State(void* request,void*,uintptr_t body,uint32_t oldState,uint32_t newState){
    NpcPositionActor actor;uint64_t revision=0;
    // Pin before the native terminal callback detaches its path/controller.
    // Registry removal may precede callback completion during native despawn.
    if(installed&&newState>=3&&newState<=5){AcquireSRWLockExclusive(&sourceLock);
        auto pin=[&](Source& s){if(s.current.revision&&s.request==reinterpret_cast<uintptr_t>(request)&&s.actor.body==body&&
           Word(body+0x50)==s.actor.id&&Word(s.request)==image+0xEB1A70&&
           Word(s.request+0x14)==body+0x2CD0&&s.request==s.control+12&&
           Word(s.control)==image+0xEC23C0&&Word(s.control+4)>0){actor=s.actor;revision=s.current.revision;s.terminalInFlight=true;return true;}return false;};
        if(!pin(source))for(auto& s:history)if(pin(s))break;
        ReleaseSRWLockExclusive(&sourceLock);}
    originalState(request,body,oldState,newState);
    if(!revision)return;
    AcquireSRWLockExclusive(&sourceLock);
    auto* s=Find(actor);if(s&&s->current.revision==revision){s->terminalInFlight=false;
        EndSource(*s,newState==3?alien_traversal::End::Completed:newState==4?alien_traversal::End::Failed:alien_traversal::End::Cancelled);}
    ReleaseSRWLockExclusive(&sourceLock);
}
}
bool AlienTraversalNativeInstall(uintptr_t base){
    if(attempted)return installed;attempted=true;image=base;if(!image)return false;
    const uint8_t update[]={0x6A,0xFF,0x68,0x98,0x97,0x12,0x01},state[]={0x64,0xA1,0,0,0,0};
    uint8_t actual[7]{};
    // Absolute SEH immediate is image-relative on ASLR builds.
    if(!Copy(image+0x30A940,actual,3)||memcmp(actual,update,3)||Word(image+0x30A943)!=image+0xD29798||
       !Copy(image+0x281270,actual,sizeof(state))||memcmp(actual,state,sizeof(state))||
       Word(image+0xEB1A78)!=image+0x281270||Word(image+0xEB1A7C)!=image+0x279A30)return false;
    installed=HookFunction(reinterpret_cast<void*>(image+0x30A940),reinterpret_cast<void*>(&Update),reinterpret_cast<void**>(&originalUpdate))&&
        HookFunction(reinterpret_cast<void*>(image+0x281270),reinterpret_cast<void*>(&State),reinterpret_cast<void**>(&originalState));
    return installed;
}
bool AlienTraversalNativeAvailable(){return installed;}
bool AlienTraversalNativeCapture(const NpcPositionActor& actor,alien_traversal::Event& out){
    out={};AcquireSRWLockShared(&sourceLock);
    const auto* s=Find(actor);
    const bool valid=installed&&!historyOverflow&&s&&!s->failed&&s->count;
    if(valid)out=s->queue[0];ReleaseSRWLockShared(&sourceLock);return valid;
}
void AlienTraversalNativeCaptured(uint64_t revision,uint32_t sequence){
    AcquireSRWLockExclusive(&sourceLock);
    auto consume=[&](Source& s){if(s.count&&s.queue[0].revision==revision&&s.queue[0].sequence==sequence){
        for(unsigned i=1;i<s.count;++i)s.queue[i-1]=s.queue[i];--s.count;return true;}return false;};
    if(!consume(source))for(auto& s:history)if(consume(s)){if(!s.count&&!s.failed&&s.current.phase==alien_traversal::Phase::Ended)s={};break;}
    ReleaseSRWLockExclusive(&sourceLock);
}
bool AlienTraversalNativeSourceFailed(const NpcPositionActor& actor){AcquireSRWLockShared(&sourceLock);const auto* s=Find(actor);
    const bool failed=historyOverflow||(s&&(s->failed||(!s->terminalInFlight&&s->current.revision&&s->current.phase!=alien_traversal::Phase::Ended&&
        (s->lost||(s==&source&&!SourceIdentity())))));
    ReleaseSRWLockShared(&sourceLock);return failed;}
bool AlienTraversalNativeSourceIdle(const NpcPositionActor& actor){
    AcquireSRWLockShared(&sourceLock);const auto* s=Find(actor);
    const bool idle=installed&&!historyOverflow&&(!s||(!s->failed&&!s->lost&&!s->terminalInFlight&&
        (!s->current.revision||s->current.phase==alien_traversal::Phase::Ended)));
    ReleaseSRWLockShared(&sourceLock);return idle;
}
bool AlienTraversalNativeEnrollSource(const NpcPositionActor& actor){
    AcquireSRWLockExclusive(&sourceLock);
    bool valid=installed&&!historyOverflow;
    auto check=[&](const Source& s){
        if(!SameActor(s.actor,actor))return true;
        return !s.failed&&!s.lost&&!s.terminalInFlight&&
            (!s.current.revision||s.current.phase==alien_traversal::Phase::Ended);
    };
    valid=valid&&check(source);for(const auto& s:history)valid=valid&&check(s);
    if(valid){
        // Every retained transition for this exact lifetime precedes the new
        // recording. Only a genuine terminal receipt makes it discardable.
        if(SameActor(source.actor,actor))source={};
        for(auto& s:history)if(SameActor(s.actor,actor))s={};
    }
    ReleaseSRWLockExclusive(&sourceLock);return valid;
}
void AlienTraversalNativeClearSource(){AcquireSRWLockExclusive(&sourceLock);source={};for(auto& s:history)s={};historyOverflow=false;ReleaseSRWLockExclusive(&sourceLock);}
}
