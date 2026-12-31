#include "game/full_player_death.h"
#include "game/full_player_copy.h"
#include "game/character_spawn.h"
#include "core/hooks.h"
#include "core/log.h"
#include <windows.h>
#include <atomic>
#include <cstring>

namespace aimp { namespace {
uintptr_t imageBase=0;
bool installed=false,attempted=false;
struct Gate {uintptr_t rva,skip;void* original=nullptr;};
Gate gates[]={{0x3B8AAD,0x3B8B7D},{0x3900E,0x390B5}};
std::atomic<unsigned> excluded[2]{};
std::atomic<bool> localDeath{false};
std::atomic<unsigned> localDeathGeneration{0};

uintptr_t __stdcall Choose(uintptr_t body,unsigned site){
    const auto& gate=gates[site];
    if(installed&&FullPlayerCopyIsLocalPlayer(body)){
        const auto generation=CharacterSpawnGeneration();
        localDeathGeneration.store(generation);
        if(!localDeath.exchange(true))
            AIMP_INFO("full-player death: local player death seen siteRva=%08X body=%08X generation=%u thread=%lu",
                gate.rva,body,generation,GetCurrentThreadId());
    }
    // Unlike equipment/input admission, this must still hold after health zero,
    // a finished paired action, or unrelated local-context drift. OwnsBody checks
    // the exact generation, body, ID, complete entity pair and recognition owner.
    if(installed&&FullPlayerCopyOwnsBody(body)){
        const auto count=++excluded[site];
        if(count<=8||(count&255)==0)
            AIMP_INFO("full-player death: isolated local session siteRva=%08X body=%08X generation=%u count=%u thread=%lu; native actor death retained",
                gate.rva,body,CharacterSpawnGeneration(),count,GetCurrentThreadId());
        return imageBase+gate.skip;
    }
    return reinterpret_cast<uintptr_t>(gate.original);
}
// Same continuation ABI as the paired gates, but the dying body is EBP at
// 3B8AAD and EDI at3900E. Save all native state before entering C++.
#define DEATH_GATE(Name,Index,Subject) __declspec(naked) void Name(){ \
    __asm push 0 \
    __asm pushfd \
    __asm pushad \
    __asm mov ebx,esp \
    __asm sub esp,528 \
    __asm and esp,0fffffff0h \
    __asm fxsave [esp] \
    __asm push Index \
    __asm push Subject \
    __asm call Choose \
    __asm mov [ebx+36],eax \
    __asm fxrstor [esp] \
    __asm mov esp,ebx \
    __asm popad \
    __asm popfd \
    __asm ret \
}
DEATH_GATE(LocalGameOver,0,ebp)
DEATH_GATE(LocalDeathReport,1,edi)
#undef DEATH_GATE
}
bool FullPlayerLocalDeathSeen(){
    return localDeath.load()&&localDeathGeneration.load()==CharacterSpawnGeneration();
}
bool FullPlayerDeathInstall(uintptr_t base){
    if(installed)return imageBase==base;
    if(attempted)return false;
    // Retail dde665...; both branches are AFTER the native player-profile
    // predicate. Game-over skips BEFORE EnterCriticalSection. Death reporting
    // skips BEFORE PUSH EBP, and rejoins before actor kill bookkeeping.
    uint8_t gameOver[]={0xA1,0,0,0,0,0x8B,0x70,0x48,0x8B,0x46,0x14};
    const auto world=static_cast<uint32_t>(base+0x12F0C88);
    std::memcpy(gameOver+1,&world,4);
    const uint8_t report[]={0x55,0x85,0xF6,0x74,0x64,0x8B,0xCE,0xE8,0xF6,0xF7,0xFF,0xFF,0x84,0xC0};
    const uint8_t gameOverEnd[]={0x8B,0x4C,0x24,0x14,0x5F,0x5E,0x5D,0x5B,0x64,0x89,0x0D,0,0,0,0};
    const uint8_t reportEnd[]={0x85,0xF6,0x74,0x34,0x8B,0xB6,0x1C,0x03,0,0,0x85,0xF6};
    __try{
        if(std::memcmp(reinterpret_cast<void*>(base+gates[0].rva),gameOver,sizeof(gameOver))||
           std::memcmp(reinterpret_cast<void*>(base+gates[1].rva),report,sizeof(report))||
           std::memcmp(reinterpret_cast<void*>(base+gates[0].skip),gameOverEnd,sizeof(gameOverEnd))||
           std::memcmp(reinterpret_cast<void*>(base+gates[1].skip),reportEnd,sizeof(reportEnd)))return false;
    }__except(EXCEPTION_EXECUTE_HANDLER){return false;}
    attempted=true;imageBase=base;
    if(!HookFunction(reinterpret_cast<void*>(base+gates[0].rva),reinterpret_cast<void*>(&LocalGameOver),&gates[0].original)||
       !HookFunction(reinterpret_cast<void*>(base+gates[1].rva),reinterpret_cast<void*>(&LocalDeathReport),&gates[1].original))return false;
    installed=true;
    AIMP_INFO("full-player death: two scoped session gates installed base=%08X gameOverRva=3B8AAD deathReportRva=3900E; actor lifecycle unchanged",base);
    return true;
}
}
