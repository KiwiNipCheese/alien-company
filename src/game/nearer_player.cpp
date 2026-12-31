#include "game/nearer_player.h"
#include "game/nearer_player_policy.h"
#include "game/alien_perception.h"
#include "game/character_spawn.h"
#include "game/spectate_gate.h"
#include "core/hooks.h"
#include "core/log.h"
#include "core/config.h"
#include <windows.h>
#include <cstdio>
#include <cstring>

namespace aimp { namespace {
namespace np=nearer_player;
uintptr_t base=0;bool attempted=false,sightInstalled=false,preyInstalled=false,idleVerified=false;
SRWLOCK lock=SRWLOCK_INIT;
struct Lock {Lock(){AcquireSRWLockExclusive(&lock);}~Lock(){ReleaseSRWLockExclusive(&lock);}};
bool Copy(uintptr_t at,void* out,size_t n){if(!at)return false;
    __try{std::memcpy(out,reinterpret_cast<void*>(at),n);return true;}__except(EXCEPTION_EXECUTE_HANDLER){return false;}}
uint32_t Word(uintptr_t at){uint32_t v=0;Copy(at,&v,4);return v;}
bool Pos(uintptr_t body,float out[3]){return body&&Copy(body+0x70,out,12)&&np::Finite(out);}
// The client's current copy (alien_perception.cpp: host, gameplay admitted, full identity checks).
uintptr_t CopyBody(){uintptr_t body=0;uint32_t generation=0;return AlienPerceptionNoticeCopy(body,generation)?body:0;}

struct SightCounts {uint32_t calls=0,withCopy=0,copyNearer=0,retailPriority=0,priority=0,promoted=0,answered=0,refused=0;
    uint32_t backlogMax[4]{};};
struct PreyCounts {uint32_t calls=0,withCopy=0,copyNearer=0,retailRelevant=0,relevant=0,promoted=0,answered=0,refused=0;};
struct IdleCounts {uint32_t calls=0,withCopy=0,copyNearer=0,answered=0,switches=0,refused=0,lastNpcId=0;};
SightCounts sight;PreyCounts prey;IdleCounts idle;

// Ray pools (3F98A0 / 3F3440): pool k at 1708950 + k*D010, write counter +D000, read counter +D004.
uint32_t Backlog(unsigned pool){const auto p=base+0x1308950+pool*0xD010;return Word(p+0xD000)-Word(p+0xD004);}

// 325867: ecx = players[0] (or 0), [esp+18] one body of the pair, [[ebp+8]+8] the other.
uintptr_t __stdcall SightPlayer(uintptr_t player,uintptr_t ebp,uintptr_t esp){
    if(!player)return player;   // retail: no player -> priority 1 for every ray
    const auto copy=CopyBody();
    if(!copy){Lock l;++sight.calls;return player;}
    const auto context=Word(ebp+8),a=Word(esp+0x18),b=context?Word(context+8):0;
    float pa[3],pb[3],host[3],other[3];
    if(copy==player||!Pos(a,pa)||!Pos(b,pb)||!Pos(player,host)||!Pos(copy,other)){Lock l;++sight.calls;++sight.refused;return player;}
    const auto c=np::Sight(pa,pb,host,other);
    const bool enabled=Config::Get().ownershipNearerSight;
    uint32_t backlog[4];for(unsigned k=0;k<4;++k)backlog[k]=Backlog(k);
    Lock l;++sight.calls;++sight.withCopy;
    for(unsigned k=0;k<4;++k)if(backlog[k]<=0x100&&backlog[k]>sight.backlogMax[k])sight.backlogMax[k]=backlog[k];
    if(c.copy)++sight.copyNearer;
    if(c.retailPriority)++sight.retailPriority;
    if(c.priority)++sight.priority;
    if(c.priority&&!c.retailPriority)++sight.promoted;
    if(!enabled||!c.copy)return player;
    ++sight.answered;return copy;
}
// 2D718C: eax = players[0], ecx = the record's target body + 70.
uintptr_t __stdcall PreyPlayer(uintptr_t player,uintptr_t targetPosition){
    if(!player||!targetPosition)return player;
    const auto copy=CopyBody();
    if(!copy){Lock l;++prey.calls;return player;}
    float target[3],host[3],other[3];
    if(copy==player||!Copy(targetPosition,target,12)||!np::Finite(target)||!Pos(player,host)||!Pos(copy,other)){Lock l;++prey.calls;++prey.refused;return player;}
    const auto c=np::Prey(target,host,other);
    const bool enabled=Config::Get().ownershipNearerPrey;
    Lock l;++prey.calls;++prey.withCopy;
    if(c.copy)++prey.copyNearer;
    if(c.retailRelevant)++prey.retailRelevant;
    if(c.relevant)++prey.relevant;
    if(c.relevant&&!c.retailRelevant)++prey.promoted;
    if(!enabled||!c.copy)return player;
    ++prey.answered;return copy;
}

// The idle fallback's per-NPC choice (hysteresis), keyed by body and spawn generation.
struct IdleRow {uintptr_t npc=0;uint32_t generation=0;bool copy=false;};
constexpr unsigned kIdleRows=48;IdleRow idleRows[kIdleRows];unsigned idleNext=0;

uintptr_t sightOriginal=0,preyOriginal=0;
__declspec(naked) void SightGate(){
    __asm pushfd
    __asm pushad
    __asm mov ebx,esp
    __asm sub esp,528
    __asm and esp,0fffffff0h
    __asm fxsave [esp]
    __asm lea eax,[ebx+36]          // esp at 325867
    __asm push eax
    __asm push dword ptr [ebx+8]    // ebp
    __asm push dword ptr [ebx+24]   // ecx = players[0]
    __asm call SightPlayer
    __asm mov dword ptr [ebx+24],eax
    __asm fxrstor [esp]
    __asm mov esp,ebx
    __asm popad
    __asm popfd
    __asm jmp dword ptr [sightOriginal]
}
__declspec(naked) void PreyGate(){
    __asm pushfd
    __asm pushad
    __asm mov ebx,esp
    __asm sub esp,528
    __asm and esp,0fffffff0h
    __asm fxsave [esp]
    __asm push dword ptr [ebx+24]   // ecx = target + 70
    __asm push dword ptr [ebx+28]   // eax = players[0]
    __asm call PreyPlayer
    __asm mov dword ptr [ebx+28],eax
    __asm fxrstor [esp]
    __asm mov esp,ebx
    __asm popad
    __asm popfd
    __asm jmp dword ptr [preyOriginal]
}
bool Match(uintptr_t rva,const char* bytes,size_t n){uint8_t actual[32]{};return n<=sizeof(actual)&&Copy(base+rva,actual,n)&&!std::memcmp(actual,bytes,n);}
bool Calls(uintptr_t at,uintptr_t target){uint8_t op=0;return Copy(base+at,&op,1)&&op==0xE8&&Word(base+at+1)==uint32_t(target-(at+5));}
const char* Bit(bool v){return v?"true":"false";}
}

void NearerPlayerInstall(){
    if(attempted)return;attempted=true;base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    const auto world=base+0x12F0C88;
    // 325829 mov ecx,[world]; 325847 mov eax,[ecx+8]; 325853 cmp [eax+84],ebx; jbe 325865;
    // mov edx,[eax+80]; mov ecx,[edx]; jmp 325867; 325865 xor ecx,ecx;
    // 325867 mov edx,[esp+18]; mov eax,[ebp+8]; mov eax,[eax+8]; 325925 movss xmm1,[11EDCAC] (= 400).
    const bool sightBytes=Match(0x325829,"\x8B\x0D",2)&&Word(base+0x32582B)==world&&Match(0x325847,"\x8B\x41\x08",3)&&
        Match(0x325853,"\x39\x98\x84\x00\x00\x00\x76\x0A\x8B\x90\x80\x00\x00\x00\x8B\x0A\xEB\x02\x33\xC9",20)&&
        Match(0x325867,"\x8B\x54\x24\x18\x8B\x45\x08\x8B\x40\x08",10)&&Match(0x325925,"\xF3\x0F\x10\x0D",4)&&Word(base+0x325929)==base+0xDEDCAC&&
        Calls(0x3259F5,0x3F9AD0);
    // 2D7152 mov eax,[world]; 2D715F mov eax,[eax+8]; 2D7173 cmp [eax+84],edx; jbe 2D71D2;
    // 2D717B mov ecx,[esi+42C]; mov edx,[eax+80]; mov eax,[edx]; add ecx,70;
    // 2D718C push ecx; lea ecx,[ebp-50]; push ecx; lea ecx,[eax+70]; call 001660.
    const bool preyBytes=Match(0x2D7152,"\xA1",1)&&Word(base+0x2D7153)==world&&Match(0x2D715F,"\x8B\x40\x08",3)&&
        Match(0x2D7173,"\x39\x90\x84\x00\x00\x00\x76\x57",8)&&
        Match(0x2D717B,"\x8B\x8E\x2C\x04\x00\x00\x8B\x90\x80\x00\x00\x00\x8B\x02\x83\xC1\x70",17)&&
        Match(0x2D718C,"\x51\x8D\x4D\xB0\x51\x8D\x48\x70",8)&&Calls(0x2D7194,0x001660);
    // 00C285 call 0A3D0; mov edi,eax; test edi,edi; jne 00C29F; push eax; 00C291 call 38BAF0; 00C296 mov edi,eax.
    idleVerified=Calls(0xC285,0x0A3D0)&&Match(0xC28A,"\x8B\xF8\x85\xFF\x75\x0F\x50",7)&&Calls(0xC291,0x38BAF0)&&Match(0xC296,"\x8B\xF8\x83\xC4\x04",5);
    {HookActivationBatch batch;
     if(sightBytes)sightInstalled=HookFunction(reinterpret_cast<void*>(base+0x325867),reinterpret_cast<void*>(&SightGate),reinterpret_cast<void**>(&sightOriginal));
     if(preyBytes)preyInstalled=HookFunction(reinterpret_cast<void*>(base+0x2D718C),reinterpret_cast<void*>(&PreyGate),reinterpret_cast<void**>(&preyOriginal));
     if(!batch.Commit())sightInstalled=preyInstalled=false;}
    AIMP_INFO("nearer player: sight-ray priority 325867 hook=%d, prey relevance 2D718C hook=%d, idle fallback 00C296 verified=%d",
        sightInstalled?1:0,preyInstalled?1:0,idleVerified?1:0);
}
uintptr_t NearerPlayerIdle(uintptr_t machine,uintptr_t player){
    if(!idleVerified||!player||!machine)return player;
    const auto copy=CopyBody();
    if(!copy){Lock l;++idle.calls;return player;}
    const auto npc=Word(machine);float at[3],host[3],other[3];
    if(copy==player||npc==copy||!Pos(npc,at)||!Pos(player,host)||!Pos(copy,other)){Lock l;++idle.calls;++idle.refused;return player;}
    if(spectate_gate::Shielded(player)||spectate_gate::Shielded(copy))return spectate_gate::Shielded(player)?copy:player; // one is down
    const auto generation=CharacterSpawnGeneration();const bool enabled=Config::Get().ownershipNearerIdle;
    Lock l;++idle.calls;++idle.withCopy;
    IdleRow* row=nullptr;for(auto& r:idleRows)if(r.npc==npc&&r.generation==generation){row=&r;break;}
    if(!row){row=&idleRows[idleNext++%kIdleRows];*row={npc,generation,false};}
    const bool copyNow=np::IdleCopy(row->copy,at,host,other);
    if(copyNow!=row->copy){++idle.switches;row->copy=copyNow;}
    if(copyNow)++idle.copyNearer;
    if(!enabled||!copyNow)return player;
    ++idle.answered;idle.lastNpcId=Word(npc+0x50);return copy;
}
std::string NearerPlayerJson(){
    const auto& cfg=Config::Get();uint32_t backlog[4]{};
    if(sightInstalled)for(unsigned k=0;k<4;++k)backlog[k]=Backlog(k);
    char out[1400];Lock l;
    _snprintf_s(out,sizeof(out),_TRUNCATE,"{\"installed\":{\"sight\":%s,\"prey\":%s,\"idle\":%s},\"enabled\":{\"sight\":%s,\"prey\":%s,\"idle\":%s},"
        "\"sight\":{\"calls\":%u,\"withCopy\":%u,\"copyNearer\":%u,\"retailPriority\":%u,\"priority\":%u,\"promoted\":%u,\"answered\":%u,\"refused\":%u,"
        "\"backlog\":[%u,%u,%u,%u],\"backlogMax\":[%u,%u,%u,%u]},"
        "\"prey\":{\"calls\":%u,\"withCopy\":%u,\"copyNearer\":%u,\"retailRelevant\":%u,\"relevant\":%u,\"promoted\":%u,\"answered\":%u,\"refused\":%u},"
        "\"idle\":{\"calls\":%u,\"withCopy\":%u,\"copyNearer\":%u,\"answered\":%u,\"switches\":%u,\"refused\":%u,\"lastNpcId\":%u}}",
        Bit(sightInstalled),Bit(preyInstalled),Bit(idleVerified),Bit(cfg.ownershipNearerSight),Bit(cfg.ownershipNearerPrey),Bit(cfg.ownershipNearerIdle),
        sight.calls,sight.withCopy,sight.copyNearer,sight.retailPriority,sight.priority,sight.promoted,sight.answered,sight.refused,
        backlog[0],backlog[1],backlog[2],backlog[3],sight.backlogMax[0],sight.backlogMax[1],sight.backlogMax[2],sight.backlogMax[3],
        prey.calls,prey.withCopy,prey.copyNearer,prey.retailRelevant,prey.relevant,prey.promoted,prey.answered,prey.refused,
        idle.calls,idle.withCopy,idle.copyNearer,idle.answered,idle.switches,idle.refused,idle.lastNpcId);
    return out;
}
}
