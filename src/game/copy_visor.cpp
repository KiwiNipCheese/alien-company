// The helmet glass and the suit's small lights on the partner (copy_visor.h). Lifetime as the torch's light (full_player_torch.cpp).
#include "game/copy_visor.h"
#include "game/visor_place.h"
#include "game/copy_pose.h"
#include "game/copy_smooth.h"
#include "game/character_spawn.h"
#include "game/full_player_copy.h"
#include "game/full_player_equipment.h"
#include "game/private_hiding_graph.h"
#include "core/log.h"
#include <windows.h>
#include <cstdio>
#include <cstring>

namespace aimp { namespace {
constexpr uint32_t kVisor=0x1D6BC584;
constexpr uintptr_t kSection=0x134EF48,kManager=0x134EF40,kSetTransform=0x4BC500;
constexpr uint32_t kSettleMs=1000,kFreshMs=500;
constexpr float kPark=-200.f;
enum class Graph:uint8_t{Idle,Ready,Retiring,Failed};
SRWLOCK lock=SRWLOCK_INIT;uintptr_t base=0;
struct {private_hiding_graph::Lease lease;Graph state=Graph::Idle;uintptr_t body=0;uint32_t generation=0,created=0,retired=0,placed=0,parked=0;bool released=false;const char* reason="not_created";float at[3]{},head=-1;} v;
uint32_t admittedSince=0;
bool Copy(uintptr_t at,void* out,size_t n){if(!at)return false;__try{std::memcpy(out,reinterpret_cast<const void*>(at),n);return true;}__except(EXCEPTION_EXECUTE_HANDLER){return false;}}
uint32_t Word(uintptr_t at){uint32_t w=0;return Copy(at,&w,4)?w:0;}
bool ReadWord(uintptr_t at,uint32_t* out){return at&&Copy(at,out,4);}
bool Place(const float m[12]){
    using Set=void(__cdecl*)(void*,const float*);if(!v.lease.temporary)return false;
    __try{reinterpret_cast<Set>(base+kSetTransform)(&v.lease.temporary,m);return true;}__except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
void Park(uintptr_t body){float root[3]{};Copy(body+0x70,root,12);const float m[12]={1,0,0,root[0],0,1,0,root[1]+kPark,0,0,1,root[2]};if(Place(m))++v.parked;}
void Retire(){
    if(!v.released){
        if(v.lease.attempted&&!private_hiding_graph::PrepareRetirement(v.lease,base,v.generation)){v.state=Graph::Failed;v.reason=private_hiding_graph::Read(v.lease).reason;return;}
        v.released=true;}
    const auto r=private_hiding_graph::Retire(v.lease,base,v.generation);
    if(r==private_hiding_graph::Retirement::Refused){v.state=Graph::Failed;v.reason=private_hiding_graph::Read(v.lease).reason;}
    if(r==private_hiding_graph::Retirement::Ready){v.state=Graph::Idle;v.reason="retired";++v.retired;v.body=0;v.released=false;}
}
const char* Make(const FullPlayerNativeContext& c,uint32_t generation){
    if(v.lease.retired&&!private_hiding_graph::RearmIfRetired(v.lease))return "visor_lease_unreusable";
    v.lease.ownerBody=c.local;v.lease.ownerId=Word(c.local+0x50);v.generation=generation;v.body=c.body;v.released=false;
    if(!private_hiding_graph::Create(v.lease,base,generation,ReadWord,kVisor))return v.lease.reason&&std::strcmp(v.lease.reason,"not_created")?v.lease.reason:"visor_factory_failed";
    ++v.created;Park(c.body);AIMP_INFO("copy visor: the partner's helmet glass and suit lights are made (temporary %08X)",unsigned(v.lease.temporary));return nullptr;
}
}
void CopyVisorForget(bool newWorld){
    if(!base)return;auto* section=reinterpret_cast<CRITICAL_SECTION*>(base+kSection);EnterCriticalSection(section);AcquireSRWLockExclusive(&lock);
    const bool world=v.lease.attempted&&v.lease.generation==CharacterSpawnGeneration()&&v.lease.manager==Word(base+kManager);
    if((v.state==Graph::Failed||(newWorld&&v.lease.attempted&&!world))&&(v.lease.retired||!v.lease.attempted||private_hiding_graph::Abandon(v.lease,"copy's visor"))){
        v.state=Graph::Idle;v.reason="last_friends_visor_forgotten";v.body=0;v.released=false;}
    ReleaseSRWLockExclusive(&lock);LeaveCriticalSection(section);
}
bool CopyVisorRetired(){AcquireSRWLockShared(&lock);const auto s=v.state;ReleaseSRWLockShared(&lock);return s!=Graph::Ready&&s!=Graph::Retiring;}
void CopyVisorPhase(uintptr_t image,void* manager,unsigned mode){
    if(mode==1||mode==2||!image)return;
    const bool here=CharacterSpawnCopySuited();{AcquireSRWLockShared(&lock);const bool rests=v.state==Graph::Idle;ReleaseSRWLockShared(&lock);if(!here&&rests)return;}
    base=image;auto* section=reinterpret_cast<CRITICAL_SECTION*>(base+kSection);EnterCriticalSection(section);
    if(Word(base+kManager)!=reinterpret_cast<uintptr_t>(manager)){LeaveCriticalSection(section);return;}
    AcquireSRWLockExclusive(&lock);
    FullPlayerNativeContext c;const bool copy=FullPlayerCopyContext(c,true);const auto generation=CharacterSpawnGeneration();const auto now=GetTickCount();
    if(v.state==Graph::Ready&&v.generation!=generation){v.state=Graph::Failed;v.reason="generation_changed";}
    if(v.state==Graph::Ready&&(!copy||c.body!=v.body||!here)){Park(v.body);v.state=Graph::Retiring;}
    if(v.state==Graph::Retiring)Retire();
    if(copy&&here){
        if(!FullPlayerRemoteGameplayAdmitted())admittedSince=0;else if(!admittedSince)admittedSince=now?now:1;
        if(v.state==Graph::Idle&&admittedSince&&now-admittedSince>=kSettleMs){
            if(const char* why=Make(c,generation)){v.reason=why;AIMP_WARN("copy visor: %s",why);v.state=v.lease.attempted&&!v.lease.failed&&!v.lease.retired?Graph::Retiring:Graph::Failed;}
            else{v.state=Graph::Ready;v.reason="ready";}}
        if(v.state==Graph::Ready){
            alignas(16) float body[16];float t[3],q[4],head[3]{},m[12],root[3]{},glide[3]{};uint32_t age=0;
            const bool known=CopyPoseTorso(c.body,t,q,head,age)&&age<kFreshMs&&Copy(c.body+0x400,body,64)&&Copy(c.body+0x70,root,12);
            if(known)CopySmoothOffset(c.body,root,glide);
            float upright[4];visor_place::OnChest(q,upright);
            if(known&&visor_place::At(t,upright,body,glide,m)){if(Place(m)){++v.placed;v.reason="placed";for(unsigned j=0;j<3;++j)v.at[j]=m[4*j+3];v.head=visor_place::FromHead(t,upright,head);}else v.reason="place_fault";}
            else{Park(c.body);v.reason=known?"hidden":"not_drawn";}}
    }else admittedSince=0;
    ReleaseSRWLockExclusive(&lock);LeaveCriticalSection(section);
}
std::string CopyVisorJson(){
    AcquireSRWLockShared(&lock);char out[320];const char* names[]={"idle","ready","retiring","failed"};
    std::snprintf(out,sizeof(out),"{\"suited\":%s,\"state\":\"%s\",\"reason\":\"%s\",\"created\":%u,\"retired\":%u,\"placed\":%u,\"parked\":%u,\"at\":[%.3f,%.3f,%.3f],\"headM\":%.3f}",
        CharacterSpawnCopySuited()?"true":"false",names[unsigned(v.state)],v.reason?v.reason:"",v.created,v.retired,v.placed,v.parked,v.at[0],v.at[1],v.at[2],v.head);
    ReleaseSRWLockShared(&lock);return out;
}
}
