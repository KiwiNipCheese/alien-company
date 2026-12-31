#include "game/alert_trace.h"
#include "core/hooks.h"
#include "core/log.h"
#include "core/twin.h"
#include <windows.h>
#include <intrin.h>
#include <atomic>
#include <cstring>

// Twin testbed diagnostic: who escalates NPC alertness. Retail RVA 320090 is
// the native SetAlertness, thiscall(alertSystem, value) RET4; alertSystem+4 is
// the AI component (body at +128), +8 the current value. The detour only
// records the call and forwards it unchanged.
namespace aimp { namespace {
uintptr_t base=0;bool installed=false,attempted=false;
using SetAlertFn=void(__thiscall*)(void*,uint32_t);
SetAlertFn original=nullptr;
std::atomic<unsigned> logged{0},calls{0};
// The last transitions (any count, not only the logged ones) for the twin
// status: actor id, before -> after, the caller (RVA, 0 = not AI.exe code,
// e.g. a twin lever calling 320090) and the tick.
constexpr unsigned kRing=32;AlertTraceRow ring[kRing];unsigned ringNext=0,ringCount=0;SRWLOCK ringLock=SRWLOCK_INIT;
uint32_t Word(uintptr_t at){
    if(!at)return 0;
    __try{return *reinterpret_cast<const uint32_t*>(at);}__except(EXCEPTION_EXECUTE_HANDLER){return 0;}
}
void __fastcall SetAlert(void* self,void*,uint32_t value){
    const auto system=reinterpret_cast<uintptr_t>(self);
    const auto before=Word(system+8);
    const auto caller=reinterpret_cast<uintptr_t>(_ReturnAddress());
    ++calls;
    if(value!=before){
        const auto rva=caller>base+0x1000&&caller<base+0xD9E000?uint32_t(caller-base):0u;
        AcquireSRWLockExclusive(&ringLock);
        ring[ringNext]={Word(Word(Word(system+4)+0x128)+0x50),before,value,rva,GetTickCount()};
        ringNext=(ringNext+1)%kRing;if(ringCount<kRing)++ringCount;
        ReleaseSRWLockExclusive(&ringLock);
    }
    if(value!=before&&logged.load()<160){
        const auto body=Word(Word(system+4)+0x128);
        // Up to six return addresses into AI.exe .text above this frame.
        uintptr_t stack[6]{};unsigned found=0;
        const auto* frame=reinterpret_cast<const uint32_t*>(_AddressOfReturnAddress());
        for(unsigned i=1;i<160&&found<6;++i){
            const auto v=Word(reinterpret_cast<uintptr_t>(frame+i));
            if(v>base+0x1000&&v<base+0xD9E000)stack[found++]=v-base;
        }
        ++logged;
        AIMP_INFO("alert trace: actor=%u body=%08X %u->%u caller=%06X stack=%06X,%06X,%06X,%06X,%06X,%06X thread=%lu",
            Word(body+0x50),unsigned(body),before,value,unsigned(caller-base),
            unsigned(stack[0]),unsigned(stack[1]),unsigned(stack[2]),unsigned(stack[3]),unsigned(stack[4]),unsigned(stack[5]),
            GetCurrentThreadId());
    }
    original(self,value);
}
}
void AlertTraceInstall(){
    if(attempted||!twin::Active())return;
    attempted=true;base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    const uint8_t prologue[]={0x55,0x8B,0xEC,0x83,0xE4,0xC0,0x64,0xA1,0,0,0,0};
    __try{if(std::memcmp(reinterpret_cast<void*>(base+0x320090),prologue,sizeof(prologue)))return;}
    __except(EXCEPTION_EXECUTE_HANDLER){return;}
    installed=HookFunction(reinterpret_cast<void*>(base+0x320090),reinterpret_cast<void*>(&SetAlert),reinterpret_cast<void**>(&original));
    AIMP_INFO("alert trace: twin-only SetAlertness(320090) caller log installed=%d",installed);
}
unsigned AlertTraceCalls(){return calls.load();}
unsigned AlertTraceRead(AlertTraceRow* out,unsigned capacity){
    AcquireSRWLockShared(&ringLock);unsigned n=0;
    for(unsigned i=0;i<ringCount&&n<capacity;++i)out[n++]=ring[(ringNext+kRing-ringCount+i)%kRing];
    ReleaseSRWLockShared(&ringLock);return n;
}
}
