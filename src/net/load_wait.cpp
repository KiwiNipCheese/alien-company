#include "net/load_wait.h"
#include "net/load_wait_policy.h"
#include "core/config.h"
#include "core/log.h"
#include "game/pause_native.h"
#include <windows.h>
#include <atomic>
#include <cstdio>

namespace aimp {
namespace {
// Session tick thread (Present) except the status read and the twin lever.
load_wait::Policy policy;
load_wait::In asked;
std::atomic<bool> holding{false},cancelRequested{false};
bool keyDown=false,entered=false;
uint64_t lastTick=0,ranMs=0,stoodMs=0;uint32_t entries=0,haltRefused=0;
SRWLOCK lock=SRWLOCK_INIT;

// Enter, pressed while this game has the focus.
bool Key(){
    DWORD owner=0;GetWindowThreadProcessId(GetForegroundWindow(),&owner);
    const bool down=owner==GetCurrentProcessId()&&(GetAsyncKeyState(VK_RETURN)&0x8000);
    const bool pressed=down&&!keyDown;keyDown=down;return pressed;
}
}
void LoadWaitAsk(bool wait){AcquireSRWLockExclusive(&lock);asked.asked=wait;asked.askedAt=GetTickCount64();ReleaseSRWLockExclusive(&lock);}
void LoadWaitLevelEntered(){AcquireSRWLockExclusive(&lock);entered=true;ranMs=stoodMs=0;++entries;lastTick=GetTickCount64();ReleaseSRWLockExclusive(&lock);}
const char* LoadWaitCancel(){cancelRequested=true;return "load_wait_cancel_requested";}
bool LoadWaitHolding(){return holding.load();}
uint32_t LoadWaitMs(){if(!holding.load())return 0;AcquireSRWLockShared(&lock);const auto since=policy.since;ReleaseSRWLockShared(&lock);return uint32_t(GetTickCount64()-since);}
void LoadWaitTick(bool gameplayReady){
    const auto now=GetTickCount64();const uintptr_t base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    const bool was=holding.load(),halted=PauseNativeRead().halted;   // what the game says, not what was asked of it
    const bool key=was&&Key();if(!was)keyDown=true;   // a key held from before does not count
    AcquireSRWLockExclusive(&lock);
    auto in=asked;in.now=now;in.cancel=key||cancelRequested.exchange(false);
    const int s=Config::Get().waitForFriendS;in.capMs=uint32_t(s<0?0:s>600?600:s)*1000;
    if(!Config::Get().waitForFriend)in.asked=false;
    const bool hold=policy.Step(in);const uint32_t lastMs=policy.lastMs;const char* ended=policy.ended;
    if(entered){const auto dt=now-lastTick;lastTick=now;if(gameplayReady)entered=false;else if(was&&halted)stoodMs+=dt;else ranMs+=dt;}
    ReleaseSRWLockExclusive(&lock);
    // Every tick: the request is one bit of a mask the game rewrites for itself.
    if((hold||was)&&!PauseNativeHalt(base,hold)&&hold)++haltRefused;
    holding=hold;
    if(hold&&!was)AIMP_INFO("load wait: this world stands still until the friend has loaded it (at most %d s; Enter goes on without them)",s);
    if(was&&!hold)AIMP_INFO("load wait: over after %u ms: %s",lastMs,ended);
}
std::string LoadWaitJson(){
    const auto native=PauseNativeRead();
    AcquireSRWLockShared(&lock);char out[480];
    _snprintf_s(out,sizeof(out),_TRUNCATE,"{\"mode\":%d,\"capS\":%d,\"phase\":\"%s\",\"asked\":%s,\"holds\":%u,\"heldMs\":%llu,\"ended\":\"%s\",\"haltRefused\":%u,"
        "\"halted\":%s,\"entries\":%u,\"counting\":%s,\"worldRanMs\":%llu,\"worldStoodMs\":%llu}",
        Config::Get().waitForFriend,Config::Get().waitForFriendS,load_wait::PhaseName(policy.phase),asked.asked?"true":"false",policy.holds,
        policy.Holding()?static_cast<unsigned long long>(GetTickCount64()-policy.since):static_cast<unsigned long long>(policy.lastMs),policy.ended,haltRefused,
        native.halted?"true":"false",entries,entered?"true":"false",static_cast<unsigned long long>(ranMs),static_cast<unsigned long long>(stoodMs));
    ReleaseSRWLockShared(&lock);return out;
}
}
