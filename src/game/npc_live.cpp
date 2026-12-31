#include "game/npc_live.h"
#include "game/npc_target.h"
#include "game/npc_ownership.h"
#include "game/character_spawn.h"
#include "core/hooks.h"
#include "core/log.h"
#include <windows.h>
#include <cstring>
namespace aimp { namespace {
uint32_t base=0;bool installed=false;SRWLOCK mutex=SRWLOCK_INIT;
struct Lock{Lock(){AcquireSRWLockExclusive(&mutex);}~Lock(){ReleaseSRWLockExclusive(&mutex);}};
using Scheduler=void(__thiscall*)(void*,uint32_t);Scheduler original=nullptr;
NpcLiveSnapshot status;uint32_t executor=0,pairA=0,pairB=0,link=0;
uint64_t deadline=0,nextLog=0,epoch=0;
bool Read(uint32_t at,uint32_t* out){__try{memcpy(out,reinterpret_cast<void*>(at),4);return true;}__except(EXCEPTION_EXECUTE_HANDLER){return false;}}
uint32_t Word(uint32_t at){uint32_t n=0;Read(at,&n);return n;}
bool Owned(){
    if(CharacterSpawnGeneration()!=status.generation)return false;
    uint32_t matches=0;for(unsigned i=1;i<18;++i)matches+=Word(base+0x1307A48+i*0xB0)==status.body;
    return matches==1 && Word(uint32_t(status.body))==base+0xEF5D80 &&
        Word(uint32_t(status.body)+0x50)==status.id && Word(uint32_t(status.body)+0x54)==pairA &&
        Word(uint32_t(status.body)+0x58)==pairB && Word(uint32_t(status.body)+0x7C8)==link &&
        Word(uint32_t(status.body)+0x34D8)==executor && Word(executor)==base+0xEEDF24 &&
        Word(executor+0xC)==status.body && Word(executor+0x10)==status.id;
}
void End(const char* reason){status.active=false;status.state=reason;status.remainingMs=0;++epoch;}
void __fastcall Observe(void* self,void*,uint32_t argument){
    NpcTargetVisit(reinterpret_cast<uintptr_t>(self),argument);
    NpcOwnershipExecutorVisit(reinterpret_cast<uintptr_t>(self));   // twin client counter only
    uint64_t admitted=0;
    {Lock lock;
        if(status.active && reinterpret_cast<uintptr_t>(self)==executor){
            if(!Owned())End("actor_changed");
            else if(GetTickCount64()>=deadline)End("timeout");
            else {
                admitted=epoch;++status.schedulerCalls;
                if(argument==0)++status.arg0;else if(argument==1)++status.arg1;else ++status.argOther;
                if(ReadNpcObservation(base,uint32_t(status.body),status.id,executor,Read,status.before))++status.contextSamples;
                else ++status.readFailures;
            }
        }
    }
    // Never hold our lock across native code: callbacks may recurse into this scheduler.
    original(self,argument);
    {Lock lock;
        if(admitted && admitted==epoch && status.active){
            if(!Owned()){End("actor_changed");return;}
            NpcObservation after;
            if(ReadNpcObservation(base,uint32_t(status.body),status.id,executor,Read,after)){
                ++status.contextSamples;if(after.fingerprint!=status.after.fingerprint)++status.changes;
                status.after=after;
            }else ++status.readFailures;
        }
    }
}
}
void NpcLiveInstall(){
    if(installed)return;base=uint32_t(reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr)));
    const uint8_t signature[]={0x83,0xEC,0x08,0x53,0x55,0x56,0x8B,0xF1};
    uint32_t words[2]{};
    if(!Read(base+0x32B880,&words[0])||!Read(base+0x32B884,&words[1])||
       memcmp(words,signature,8)||Word(base+0xEEDF24)!=base+0x3260F0){
        AIMP_WARN("npc live: scheduler signature mismatch");return;
    }
    installed=HookFunction(reinterpret_cast<void*>(base+0x32B880),reinterpret_cast<void*>(&Observe),reinterpret_cast<void**>(&original));
    AIMP_INFO("npc live: observer installed=%d; native scheduler always preserved",installed);
}
const char* NpcLiveBegin(uintptr_t actor,uint32_t id,uint32_t generation){
    Lock lock;if(!installed)return "npc_hooks_unavailable";
    if(status.active)return "npc_test_already_active";
    status={};status.installed=installed;status.body=actor;status.id=id;status.generation=generation;
    executor=Word(uint32_t(actor)+0x34D8);pairA=Word(uint32_t(actor)+0x54);
    pairB=Word(uint32_t(actor)+0x58);link=Word(uint32_t(actor)+0x7C8);
    if(!actor||!id||!generation||!executor||!link||!pairA||!pairB||!Owned()){
        End("identity_refused");return status.state;
    }
    // This is an observation admission, not a claim that requests are currently readable.
    status.active=true;status.state="active";deadline=GetTickCount64()+900000;nextLog=0;
    status.remainingMs=900000;++epoch;
    return "armed";
}
void NpcLiveStop(){Lock lock;if(status.active)End("released");}
void NpcLivePoll(){
    Lock lock;if(!status.active)return;auto now=GetTickCount64();
    if((GetAsyncKeyState(VK_F10)&0x8000)!=0)End("F10_released");
    else if(now>=deadline)End("timeout");else if(!Owned())End("actor_changed");
    else status.remainingMs=uint32_t(deadline-now);
    if(now<nextLog&&status.active)return;nextLog=now+1000;
    const auto& a=status.after;
    AIMP_INFO("npc live: %s id=%u generation=%u scheduler=%llu arg0=%llu arg1=%llu samples=%llu failures=%llu changes=%llu vectors=%u/%u/%u top=%08X:%u/%08X:%u/%08X:%u queues=%u/%u idle=%u move=%u barrier=%u",
        status.state,status.id,status.generation,status.schedulerCalls,status.arg0,status.arg1,status.contextSamples,status.readFailures,status.changes,
        a.contexts[0],a.contexts[1],a.contexts[2],a.topNode[0],a.topState[0],a.topNode[1],a.topState[1],a.topNode[2],a.topState[2],
        a.requests[0],a.requests[1],a.idleRequests,a.movementRequests,a.barriers);
}
NpcLiveSnapshot NpcLiveRead(){Lock lock;auto result=status;result.installed=installed;return result;}
}
