#include "game/full_player_paired.h"
#include "game/full_player_equipment.h"
#include "game/full_player_copy.h"
#include "game/native_health_sync.h"
#include "game/clone_player_attack.h"
#include "game/clone_struggle.h"
#include "core/hooks.h"
#include "core/log.h"
#include <windows.h>
#include <cstring>
#include <intrin.h>
namespace aimp { namespace {
uintptr_t imageBase=0;
bool installed=false;
struct Gate {uintptr_t rva,skip;unsigned role;void* original=nullptr;};
Gate gates[]={{0x275691,0x27569E,0},{0x275A0A,0x275ADC,0},
    {0x26E5D0,0x26E60A,2},{0x25F459,0x25F4B5,1},{0x25F439,0x25F445,1},
    {0x25F635,0x25F641,0},{0x25F578,0x25F584,3},
    {0x25F521,0x25F5A1,5},{0x2633F9,0x26343C,1},
    {0x25F864,0x25F8C2,4},{0x259EF6,0x259F14,3}};
bool Read(uintptr_t at,uint32_t* out){
    __try{std::memcpy(out,reinterpret_cast<void*>(at),4);return true;}
    __except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
uintptr_t __stdcall Choose(uintptr_t action,unsigned site){
    const auto& g=gates[site];
    if(g.role==5&&!FullPlayerCopyOwnsBody(action))return reinterpret_cast<uintptr_t>(g.original);
    // At25F521 ESI has already been changed from action to its victim body.
    const auto subject=g.role==5?([&](){uint32_t v=0;Read(action+0x36C,&v);return uintptr_t(v);}()):action;
    if(installed&&FullPlayerPairedOwnsAction(subject,g.role==5?3:g.role)){
        // These gates answer every frame of a grab: one line for each action and place, and again after 2 s without (the next grab's action may
        // live at the same address).
        static struct {uintptr_t action=0;uint32_t at=0;} told[std::size(gates)];
        const uint32_t now=GetTickCount();const bool fresh=told[site].action!=action||now-told[site].at>2000;
        told[site].action=action;told[site].at=now;
        if(fresh){
        AIMP_INFO("full-player paired: isolated local presentation siteRva=%08X action=%08X thread=%lu",g.rva,action,GetCurrentThreadId());}
        return imageBase+g.skip;
    }
    return reinterpret_cast<uintptr_t>(g.original);
}
// The extra stack slot holds only the chosen continuation. RET consumes it;
// every native register, flags, x87/SSE state and the original stack survive.
#define PAIRED_GATE(Name,Index) __declspec(naked) void Name(){ \
    __asm push 0 \
    __asm pushfd \
    __asm pushad \
    __asm mov ebx,esp \
    __asm sub esp,528 \
    __asm and esp,0fffffff0h \
    __asm fxsave [esp] \
    __asm push Index \
    __asm push esi \
    __asm call Choose \
    __asm mov [ebx+36],eax \
    __asm fxrstor [esp] \
    __asm mov esp,ebx \
    __asm popad \
    __asm popfd \
    __asm ret \
}
PAIRED_GATE(Inventory,0)
PAIRED_GATE(EntryUi,1)
PAIRED_GATE(BreakUi,2)
PAIRED_GATE(MashUi,3)
PAIRED_GATE(MashCompleteUi,4)
PAIRED_GATE(ShowPrompt,5)
PAIRED_GATE(HidePrompt,6)
PAIRED_GATE(HidePromptTail,7)
PAIRED_GATE(MashDecayUi,8)
PAIRED_GATE(BreakCleanupUi,9)
PAIRED_GATE(VictimCleanupUi,10)
#undef PAIRED_GATE
}
bool FullPlayerPairedOwnsAction(uintptr_t action,unsigned role){
    FullPlayerNativeContext context;
    return FullPlayerCopyContext(context,false)&&FullPlayerPairedAction(context.base,
        context.body,context.id,context.local,action,role,Read);
}
bool FullPlayerPairedInstall(uintptr_t base){
    if(installed)return imageBase==base;
    // Do not arm a player with presentation cuts but no native escape producer.
    if(!ClonePlayerAttackCameraReady()||!CloneStruggleReady())return false;
    // Hash-constrained build plus exact instruction boundaries; inspect all
    // signatures before installing any gate. No clone exists on partial failure.
    const uint8_t prefixes[][9]={{0xA1,0,0,0,0,0x8B,0x48,0x44,0xE8},
        {0xA1,0,0,0,0,0x8B,0x48,0x58,0x53},
        {0xA1,0,0,0,0,0x8B,0x48,0x58,0x53},
        {0x8B,0x46,0x44,0x8B,0x80,0x1C,0x03,0,0},
        {0xE8,0xC2,0xB7,0xDD,0xFF,0x8B,0xC8,0xE8,0x2B},
        {0xE8,0xC6,0xB5,0xDD,0xFF,0x8B,0xC8,0xE8,0xEF},
        {0xE8,0x83,0xB6,0xDD,0xFF,0x8B,0xC8,0xE8,0xEC},
        {0xE8,0xDA,0xB6,0xDD,0xFF,0x5F,0x8B,0xC8,0x5E},
        {0xE8,0x02,0x78,0xDD,0xFF,0x8B,0x4E,0x04,0x8B},
        {0xA1,0,0,0,0,0x8B,0x48,0x44,0xE8},
        {0x8B,0x0D,0,0,0,0,0x6A,0x03,0xE8}};
    constexpr unsigned gateCount=sizeof(gates)/sizeof(gates[0]);
    static_assert(sizeof(prefixes)/sizeof(prefixes[0])==gateCount);
    for(unsigned i=0;i<gateCount;++i){
        uint8_t expected[9];std::memcpy(expected,prefixes[i],9);
        if(expected[0]==0xA1){uint32_t global=static_cast<uint32_t>(base+0x12F0C88);std::memcpy(expected+1,&global,4);}
        // Victim destructor first publishes global event3 using the LOCAL
        // actor (346900 ->38BAF0), then resets shared camera. Exclude both;
        // rejoin before the clone-owned component and Peek_System publication.
        if(gates[i].rva==0x259EF6){uint32_t global=static_cast<uint32_t>(base+0x12ED2FC);std::memcpy(expected+2,&global,4);}
        __try{if(std::memcmp(reinterpret_cast<void*>(base+gates[i].rva),expected,9))return false;}
        __except(EXCEPTION_EXECUTE_HANDLER){return false;}
    }
    imageBase=base;
    if(!NativeHealthSyncInstall(base))return false;
    void* detours[]={reinterpret_cast<void*>(&Inventory),reinterpret_cast<void*>(&EntryUi),
        reinterpret_cast<void*>(&BreakUi),reinterpret_cast<void*>(&MashUi),reinterpret_cast<void*>(&MashCompleteUi),
        reinterpret_cast<void*>(&ShowPrompt),reinterpret_cast<void*>(&HidePrompt),reinterpret_cast<void*>(&HidePromptTail),reinterpret_cast<void*>(&MashDecayUi),
        reinterpret_cast<void*>(&BreakCleanupUi),reinterpret_cast<void*>(&VictimCleanupUi)};
    static_assert(sizeof(detours)/sizeof(detours[0])==gateCount);
    for(unsigned i=0;i<gateCount;++i)if(!HookFunction(reinterpret_cast<void*>(base+gates[i].rva),detours[i],&gates[i].original))return false;
    installed=true;
    AIMP_INFO("full-player paired: %u scoped native presentation gates installed base=%08X; original paired motion/damage retained",gateCount,base);
    return true;
}
}
