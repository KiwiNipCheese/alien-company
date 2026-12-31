#include "game/clone_struggle.h"
#include "game/struggle_target.h"
#include "game/clone_player_attack.h"
#include "game/full_player_copy.h"
#include "game/npc_paired_native.h"
#include "core/hooks.h"
#include "core/log.h"
#include <windows.h>
#include <intrin.h>
#include <cstring>
namespace aimp {
namespace {
uintptr_t base;
bool installed=false;
using ProducerFn=void (__thiscall*)(void*,void*);
using MashFn=void (__thiscall*)(void*,const uint32_t*);
ProducerFn original=nullptr;
SRWLOCK lock=SRWLOCK_INIT;
struct Pulse {bool pending=false;uint32_t id=0,playerId=0;uintptr_t body=0,player=0;DWORD sent=0;StruggleTarget target;};
Pulse queued;
DWORD lastPulse=0;
bool Copy(uintptr_t at,void* out,size_t count) {
    __try {memcpy(out,reinterpret_cast<const void*>(at),count);return true;}
    __except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
bool Read(uintptr_t at,uint32_t* out){return Copy(at,out,4);}
bool Focus(){DWORD pid=0;GetWindowThreadProcessId(GetForegroundWindow(),&pid);return pid==GetCurrentProcessId();}
void __fastcall Producer(void* self,void*,void* actor) {
    const uintptr_t caller=reinterpret_cast<uintptr_t>(_ReturnAddress());
    const bool allowProducer=NpcPairedNativeProducer(reinterpret_cast<uintptr_t>(actor),caller-base);
    FullPlayerCopyPairedInput(reinterpret_cast<uintptr_t>(actor),caller-base);
    if(allowProducer)original(self,actor);
    FullPlayerCopyPairedInputEnd(reinterpret_cast<uintptr_t>(actor));
    if(caller!=base+0x322111)return;
    Pulse pulse;
    AcquireSRWLockExclusive(&lock);
    if(queued.pending && queued.body==reinterpret_cast<uintptr_t>(actor)) {pulse=queued;queued.pending=false;}
    ReleaseSRWLockExclusive(&lock);
    if(!pulse.pending||FullPlayerCopyOwnsBody(reinterpret_cast<uintptr_t>(actor)))return;
    StruggleTarget live;
    if(GetTickCount()-pulse.sent>250 || !Focus() ||
       !FindCloneStruggle(base,pulse.body,pulse.id,pulse.player,pulse.playerId,Read,live) ||
       !live.SameLifetime(pulse.target)) {
        AIMP_INFO("clone struggle: pulse rejected; stale/non-victim/closed window");return;
    }
    AIMP_INFO("clone struggle: dispatch clone=%u attacker=%u action=%08X counter=%u/%u thread=%lu; native actor-update phase",
        pulse.id,live.attackerId,static_cast<unsigned>(live.action),live.counter,live.threshold,GetCurrentThreadId());
    // Exact same active-action consumer as receiver2600D0 ->25F300.
    // No progress/HP/profile/input-pointer writes and no SEH suppression around
    // engine execution. A native fault remains diagnosable by the fault recorder.
    ClonePlayerAttackPrepareBreakout(pulse.body,live.action,live.counter,live.threshold);
    reinterpret_cast<MashFn>(base+0x25F300)(reinterpret_cast<void*>(live.action),live.pair);
    // Do not dereference the old action: native dispatch may have replaced it.
    uint32_t id=0,a=0,b=0,hp=0;
    if(Read(pulse.body+0x50,&id) && id==pulse.id && Read(pulse.body+0x54,&a) && a==live.pair[0] &&
       Read(pulse.body+0x58,&b) && b==live.pair[1] && Read(pulse.body+0x33C,&hp))
        AIMP_INFO("clone struggle: after native input clone=%u HP=%u thresholdInput=%d",id,hp&0xffff,live.counter+1==live.threshold);
}
}
void CloneStruggleInstall() {
    if(installed)return;
    base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    const uint8_t entry[]={0x8B,0x4C,0x24,0x04,0x8B,0x81,0x1C,0x03,0,0};
    const uint8_t call[]={0xE8,0x1F,0xA7,0xFB,0xFF};
    const uint8_t consume[]={0x83,0xEC,0x24,0x56,0x57,0x8B,0x7C,0x24,0x30};
    uint8_t actual[10]={};
    if(!Copy(base+0x2DC830,actual,sizeof(entry)) || memcmp(entry,actual,sizeof(entry)) ||
       !Copy(base+0x32210C,actual,sizeof(call)) || memcmp(call,actual,sizeof(call)) ||
       !Copy(base+0x25F300,actual,sizeof(consume)) || memcmp(consume,actual,sizeof(consume))) {
        AIMP_WARN("clone struggle: signature mismatch; disabled");return;
    }
    installed=HookFunction(reinterpret_cast<void*>(base+0x2DC830),reinterpret_cast<void*>(&Producer),reinterpret_cast<void**>(&original));
    AIMP_INFO("clone struggle: actor-update hook=%d; opt-in Ctrl+6 pulse only during existing clone grab",installed);
}
bool CloneStruggleReady(){return installed;}
void CloneStruggleClear(){AcquireSRWLockExclusive(&lock);queued={};ReleaseSRWLockExclusive(&lock);}
void CloneStrugglePoll(){
    bool expired=false;
    AcquireSRWLockExclusive(&lock);
    if(queued.pending && GetTickCount()-queued.sent>250){queued.pending=false;expired=true;}
    ReleaseSRWLockExclusive(&lock);
    if(expired)AIMP_INFO("clone struggle: pulse expired; no matching native actor-update opportunity (nothing injected)");
}
bool CloneStrugglePulse(uint32_t id,uintptr_t body,uint32_t playerId,uintptr_t player){
    if(FullPlayerCopyOwnsBody(body))return false; // Native input producer owns this actor.
    StruggleTarget target;
    const DWORD now=GetTickCount();
    if(!installed || !Focus() || now-lastPulse<66 || !FindCloneStruggle(base,body,id,player,playerId,Read,target))return false;
    AcquireSRWLockExclusive(&lock);
    const bool accepted=!queued.pending;
    if(accepted){queued={true,id,playerId,body,player,now,target};lastPulse=now;}
    ReleaseSRWLockExclusive(&lock);
    if(accepted)AIMP_INFO("clone struggle: queued one pulse clone=%u action=%08X counter=%u/%u; expires250ms",id,static_cast<unsigned>(target.action),target.counter,target.threshold);
    return accepted;
}
}
