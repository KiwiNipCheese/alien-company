// The partner under a low table (copy_duck.h).
#include "game/copy_duck.h"
#include "game/copy_hands.h"
#include "core/config.h"
#include "core/log.h"
#include <windows.h>
#include <cstdio>
#include <cstring>

namespace aimp {
namespace {
namespace cd=copy_duck;
SRWLOCK lock=SRWLOCK_INIT;
struct State {uintptr_t body=0;cd::Duck duck;uint32_t ducks=0;} state;
bool Copy(uintptr_t at,void* out,size_t n){if(!at)return false;__try{std::memcpy(out,reinterpret_cast<const void*>(at),n);return true;}__except(EXCEPTION_EXECUTE_HANDLER){return false;}}
void Put(uintptr_t at,uint8_t v){__try{auto* p=reinterpret_cast<uint8_t*>(at);if(*p!=v)*p=v;}__except(EXCEPTION_EXECUTE_HANDLER){}}
}
void CopyDuckStep(uintptr_t body,const full_player_input::Frame& owner,bool fresh,bool held){
    uint8_t low=0;const bool copyLow=Copy(body+0x2AF,&low,1)&&low;
    bool was,on;float drop;uint32_t ducks;
    AcquireSRWLockExclusive(&lock);auto& s=state;
    if(s.body!=body){const auto n=s.ducks;s={};s.body=body;s.ducks=n;}
    was=s.duck.on;on=s.duck.Step(owner,fresh,held||!Config::Get().remoteDuck,copyLow);drop=s.duck.drop;if(on&&!was)++s.ducks;ducks=s.ducks;
    ReleaseSRWLockExclusive(&lock);
    if(on&&!was&&ducks<=8)AIMP_INFO("copy duck: its owner is %.2f m lower than crouched; the copy ducks",drop);
    // Kept while it ducks; given back once (a grab uses +2B1 itself: 26BFB2, 25B1FA).
    if(on||was){Put(body+0x2B0,on?1:0);Put(body+0x2B1,on?1:0);}
}
float CopyDuckDrop(uintptr_t body){
    AcquireSRWLockShared(&lock);const auto s=state;ReleaseSRWLockShared(&lock);
    if(s.body!=body||!s.duck.on)return 0;
    // Its action service is not updated while a grab (+297) or a command (+3570) has it: those play upright. Busy hands leave it as it is.
    uint8_t low=0;uint32_t command=0;const auto word=[](uint32_t at){uint32_t v=0;Copy(at,&v,4);return v;};
    return Copy(body+0x2AF,&low,1)&&low&&!copy_hands::Held(uint32_t(reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr))),uint32_t(body),word,Config::Get().copyFollowsBusy)&&
        Copy(body+0x3570,&command,4)&&!command?s.duck.drop:0.f;
}
std::string CopyDuckJson(){
    AcquireSRWLockShared(&lock);const auto s=state;ReleaseSRWLockShared(&lock);char out[160];
    std::snprintf(out,sizeof out,"{\"enabled\":%s,\"on\":%s,\"dropM\":%.3f,\"ducks\":%u}",Config::Get().remoteDuck?"true":"false",s.duck.on?"true":"false",s.duck.drop,s.ducks);
    return out;
}
}
