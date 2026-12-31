#include "game/fair_grab.h"
#include "game/npc_unseen_gate.h"
#include "net/fair_grab.h"
#include "net/grab_shown.h"
#include "game/full_player_copy.h"
#include "game/full_player_input.h"
#include "net/frame_window.h"
#include "core/config.h"
#include "core/hooks.h"
#include "core/log.h"
#include <windows.h>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace aimp { namespace {
namespace fg=fair_grab;
constexpr uintptr_t kWithinReach=0x2D5C60,kAlienSelector=0xECC330;
using WithinReachFn=void(__thiscall*)(void*);
WithinReachFn original=nullptr;
uintptr_t base=0;bool attempted=false,installed=false;
SRWLOCK lock=SRWLOCK_INIT;
fg::Hold holds[4];unsigned next=0;             // under lock
std::atomic<uint32_t> began{0},refusals{0},released{0},lastHeldMs{0},lastHoldMs{0};
std::atomic<uint32_t> ventRefusals{0};std::atomic<bool> inVentTold{false};   // [net] friend_in_vent

bool Copy(uintptr_t at,void* out,size_t n){
    if(!at)return false;
    __try{std::memcpy(out,reinterpret_cast<const void*>(at),n);return true;}
    __except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
uint32_t Word(uintptr_t at){uint32_t v=0;Copy(at,&v,4);return v;}
uint8_t Byte(uintptr_t at){uint8_t v=0;Copy(at,&v,1);return v;}
bool ClearReach(uintptr_t selector){
    __try{std::memset(reinterpret_cast<void*>(selector+8),0,7);return true;}
    __except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
float Apart(uintptr_t a,uintptr_t b){float p[3]{},q[3]{};return Copy(a+0x70,p,12)&&Copy(b+0x70,q,12)?std::hypot(p[0]-q[0],p[2]-q[2]):-1.f;}
void __fastcall WithinReach(void* self,void*){
    original(self);
    // Only a host with a friend has a friendBody (npc_attack_pacing.cpp, the director update).
    const auto copy=npc_unseen_gate::friendBody.load(std::memory_order_acquire);
    const auto selector=reinterpret_cast<uintptr_t>(self);
    if(!copy||Word(selector)!=base+kAlienSelector)return;
    const auto alien=Word(Word(selector+4)+0x128);
    if(!alien||Word(alien+0x34B4)!=selector||Word(Word(Word(alien+0x34A8)+0x10)+0x42C)!=copy)return;
    bool within=Byte(selector+0x0D)!=0;
    // Not for the time being: it has just let the friend go (npc_unseen_gate.h Rest). Not at all: the friend sits in a vent, this Alien stands outside.
    if(within&&(npc_unseen_gate::Resting(alien,copy,GetTickCount())||FriendOutOfReachInVent(alien,copy))){ClearReach(selector);within=false;}
    const uint32_t way=frame_window::RttMs()/2,holdMs=Config::Get().fairGrab?fg::HoldMs(frame_window::RttMs()):0;
    const uint32_t now=GetTickCount();
    AcquireSRWLockExclusive(&lock);
    fg::Hold* h=nullptr;for(auto& x:holds)if(x.attacker==alien)h=&x;
    if(!h){h=&holds[next++%4];*h={};}
    const auto step=h->Ask(alien,within,now,holdMs,Apart(alien,copy));const auto held=h->heldMs;
    ReleaseSRWLockExclusive(&lock);
    if(fg::Hold::Refuses(step)){ClearReach(selector);++refusals;}
    if(step==fg::Hold::Step::Began){++began;lastHoldMs=holdMs;
        AIMP_INFO("fair grab: Alien %u within reach of the friend at %.2f m, held back %u ms (way %u ms)",Word(alien+0x50),Apart(alien,copy),holdMs,way);}
    if(step==fg::Hold::Step::Released){++released;lastHeldMs=held;
        AIMP_INFO("fair grab: Alien %u may attack the friend at %.2f m, after %u ms (way %u ms, switch %d)",Word(alien+0x50),Apart(alien,copy),held,way,int(Config::Get().fairGrab));}
}
}
bool FriendOutOfReachInVent(uintptr_t alien,uintptr_t copy){
    if(!base||!Config::Get().friendInVent||!alien||!copy||copy!=npc_unseen_gate::friendBody.load(std::memory_order_acquire))return false;
    full_player_input::Frame owner;bool fresh=false;
    const bool sits=twinFriendInVent.load(std::memory_order_relaxed)||(FullPlayerRemoteLatestFrame(copy,owner,fresh)&&fresh&&(owner.peek&full_player_input::Frame::kInVent));
    if(!sits)inVentTold=false;
    if(!grab_shown::OutOfReach(true,sits,Byte(alien+0x2B4)!=0))return false;
    ++ventRefusals;
    if(!inVentTold.exchange(true))AIMP_INFO("fair grab: Alien %u would reach the friend at %.2f m, but the friend is in a vent and it is not: no attack",Word(alien+0x50),Apart(alien,copy));
    return true;
}
void FairGrabInstall(){
    if(attempted)return;attempted=true;base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    // xor eax,eax; mov [ecx+8],eax; mov [ecx+0C],ax; mov [ecx+0E],al; mov edx,[ecx+1C0]. Plain ret.
    static const uint8_t entry[]={0x33,0xC0,0x89,0x41,0x08,0x66,0x89,0x41,0x0C,0x88,0x41,0x0E,0x8B,0x91,0xC0,0x01,0,0};
    // The one reader: mov eax,[esp+4]; mov al,[eax+ecx+8]; ret 4, virtual +1C of the Alien's selector.
    static const uint8_t reader[]={0x8B,0x44,0x24,0x04,0x8A,0x44,0x08,0x08,0xC2,0x04,0x00};
    uint8_t actual[sizeof(entry)]{};
    if(Copy(base+kWithinReach,actual,sizeof(entry))&&!std::memcmp(actual,entry,sizeof(entry))&&Word(base+kAlienSelector+0x1C)==base+0x2D5BC0&&
       Copy(base+0x2D5BC0,actual,sizeof(reader))&&!std::memcmp(actual,reader,sizeof(reader)))
        installed=HookFunction(reinterpret_cast<void*>(base+kWithinReach),reinterpret_cast<void*>(&WithinReach),reinterpret_cast<void**>(&original));
    AIMP_INFO("fair grab: 2D5C60 hook=%d, [net] fair_grab=%d",installed,int(Config::Get().fairGrab));
}
void FairGrabReset(){AcquireSRWLockExclusive(&lock);for(auto& h:holds)h={};ReleaseSRWLockExclusive(&lock);}
std::string FairGrabJson(){
    char out[320];_snprintf_s(out,sizeof(out),_TRUNCATE,"{\"installed\":%s,\"on\":%s,\"began\":%u,\"refusals\":%u,\"released\":%u,\"lastHoldMs\":%u,\"lastHeldMs\":%u,\"friendInVent\":%u}",
        installed?"true":"false",Config::Get().fairGrab?"true":"false",began.load(),refusals.load(),released.load(),lastHoldMs.load(),lastHeldMs.load(),ventRefusals.load());
    return out;
}
}
