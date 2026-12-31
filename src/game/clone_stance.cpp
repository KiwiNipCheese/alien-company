#include "game/clone_stance.h"
#include "game/clone_movement_guard.h"
#include "core/log.h"
#include <windows.h>
#include <cstring>

namespace aimp {
namespace {
uintptr_t stanceBase=0;
bool stanceInstalled=false;
SRWLOCK stanceLock=SRWLOCK_INIT;
using StanceFn=void (__thiscall*)(void*);
StanceFn crouchFn=nullptr,standFn=nullptr;
bool StanceFocus(){DWORD pid=0;GetWindowThreadProcessId(GetForegroundWindow(),&pid);return pid==GetCurrentProcessId();}
bool (*stanceFocused)()=&StanceFocus;
bool StanceCopy(uintptr_t at,void* out,size_t count){
    __try{memcpy(out,reinterpret_cast<const void*>(at),count);return true;}
    __except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
bool StanceRead(uintptr_t at,uint32_t* out){return StanceCopy(at,out,4);}
uint32_t StanceWord(uintptr_t at){uint32_t n=0;StanceRead(at,&n);return n;}
struct StanceTarget {
    CloneMovementIdentity identity;
    uintptr_t tags=0,stack=0,top=0;
    uint32_t count=0;
    uint8_t crouched=0,forcedLow=0;
};
struct StancePending {bool active=false;DWORD at=0;StanceTarget target;};
StancePending stancePending;
bool StancePreflight(uint32_t id,uintptr_t body,StanceTarget& out){
    StanceTarget t;
    if(!ReadCloneMovementIdentity(stanceBase,body,id,StanceRead,t.identity) ||
       (t.identity.mode!=1 && t.identity.mode!=2))return false;
    t.tags=StanceWord(body+0x728);t.stack=StanceWord(body+0x1160);t.count=StanceWord(body+0x1164);
    if(!t.tags || t.tags==StanceWord(t.identity.player+0x728) || !t.stack || !t.count || t.count>32 ||
       t.stack==StanceWord(t.identity.player+0x1160))return false;
    t.top=StanceWord(t.stack+(t.count-1)*4);
    const auto vt=StanceWord(t.top),method=StanceWord(vt+0x3C);
    if(!t.top || vt<stanceBase+0xD9E000 || vt>=stanceBase+0x1236000 ||
       method<stanceBase+0x1000 || method>=stanceBase+0xD9E000 ||
       !StanceCopy(body+0x2AF,&t.crouched,1) || t.crouched>1 ||
       !StanceCopy(body+0x2B4,&t.forcedLow,1))return false;
    // Same standing restriction used by native type7 handler287B60.
    if(t.crouched && t.forcedLow)return false;
    const auto playerData=StanceWord(body+0x31C);
    uint8_t firstPerson=0;
    if(playerData && (!StanceCopy(playerData+0x48,&firstPerson,1) || firstPerson))return false;
    out=t;return true;
}
bool SameStanceTarget(const StanceTarget& a,const StanceTarget& b){
    return a.identity.Same(b.identity) && a.tags==b.tags && a.stack==b.stack &&
        a.top==b.top && a.count==b.count && a.crouched==b.crouched && a.forcedLow==b.forcedLow;
}
}
void CloneStanceInstall(uintptr_t imageBase){
    stanceBase=imageBase;
    const uint8_t down[]={0x56,0x8B,0xF1,0x80,0xBE,0x2E,0x3E,0,0,0};
    const uint8_t up[]={0x56,0x8B,0xF1,0x8A,0x86,0x34,0x3E,0,0};
    const uint8_t nativeCalls[]={0xE8,0xB3,0x32,0x14,0,0xEB,0x0C,0x83,0xF8,0x02,0x75,0x07,0x8B,0x0E,0xE8,0x35,0x32,0x14,0};
    uint8_t bytes[sizeof(nativeCalls)]={};
    stanceInstalled=StanceCopy(stanceBase+0x3CAE20,bytes,sizeof(down)) && !memcmp(bytes,down,sizeof(down)) &&
        StanceCopy(stanceBase+0x3CAE90,bytes,sizeof(up)) && !memcmp(bytes,up,sizeof(up)) &&
        StanceCopy(stanceBase+0x287BD8,bytes,sizeof(nativeCalls)) && !memcmp(bytes,nativeCalls,sizeof(nativeCalls));
    if(stanceInstalled){crouchFn=reinterpret_cast<StanceFn>(stanceBase+0x3CAE20);standFn=reinterpret_cast<StanceFn>(stanceBase+0x3CAE90);}
    AIMP_INFO("clone stance: native crouch/stand signatures=%d; Ctrl+Shift+4 opt-in, no local-player script or animation graft",stanceInstalled);
}
bool CloneStanceQueue(uint32_t id,uintptr_t body){
    StanceTarget target;
    if(!stanceInstalled || !stanceFocused() || !StancePreflight(id,body,target))return false;
    AcquireSRWLockExclusive(&stanceLock);
    bool accepted=!stancePending.active;
    if(accepted)stancePending={true,GetTickCount(),target};
    ReleaseSRWLockExclusive(&stanceLock);
    if(accepted)AIMP_INFO("clone stance: queued id=%u %s; native phase deadline250ms",id,target.crouched?"stand":"crouch");
    return accepted;
}
void CloneStanceTick(uintptr_t actor){
    AcquireSRWLockExclusive(&stanceLock);
    if(!stancePending.active || stancePending.target.identity.body!=actor){ReleaseSRWLockExclusive(&stanceLock);return;}
    const auto request=stancePending;stancePending={};
    ReleaseSRWLockExclusive(&stanceLock);
    StanceTarget live;
    if(GetTickCount()-request.at>250 || !stanceFocused() ||
       !StancePreflight(request.target.identity.id,actor,live) || !SameStanceTarget(request.target,live)){
        AIMP_INFO("clone stance: stale/paired/dead/action-changed request discarded");return;
    }
    // Native character methods used by type7 handler287B60. No global player
    // lookup, no borrowed action or animation memory, no forced uncrouch in low space.
    (live.crouched?standFn:crouchFn)(reinterpret_cast<void*>(actor));
    uint8_t actual=255;
    if(StanceWord(actor+0x50)==live.identity.id)StanceCopy(actor+0x2AF,&actual,1);
    AIMP_INFO("clone stance: native %s dispatched id=%u crouchedFlag=%u; pose/transition needs visual confirmation",
        live.crouched?"stand":"crouch",live.identity.id,actual);
}
void CloneStancePoll(){
    AcquireSRWLockExclusive(&stanceLock);
    if(stancePending.active && (GetTickCount()-stancePending.at>250 || !stanceFocused())){
        stancePending={};AIMP_INFO("clone stance: pending request expired/focus lost; no native call");
    }
    ReleaseSRWLockExclusive(&stanceLock);
}
void CloneStanceClear(){AcquireSRWLockExclusive(&stanceLock);stancePending={};ReleaseSRWLockExclusive(&stanceLock);}
}
