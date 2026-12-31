#include "game/alien_paired_native.h"
#include "game/npc_paired_native.h"
#include "game/full_player_copy.h"
#include "game/native_health_sync.h"
#include "game/alien_kill.h"
#include "game/spectate_gate.h"
#include "core/config.h"
#include "core/hooks.h"
#include "core/log.h"
#include "core/twin.h"
#include <windows.h>
#include <intrin.h>
#include <cstring>
#include <iterator>
#include <atomic>

namespace aimp { namespace {
uintptr_t image=0;bool installed=false,attempted=false;
bool Read(uintptr_t at,uint32_t* out){if(!at)return false;
    __try{std::memcpy(out,reinterpret_cast<void*>(at),4);return true;}
    __except(EXCEPTION_EXECUTE_HANDLER){return false;}}
uint32_t Word(uintptr_t at){uint32_t v=0;Read(at,&v);return v;}
bool RemoteVictim(uintptr_t action){
    FullPlayerNativeContext c;
    // Cleanup may outlive network admission and its attacker. The still-current
    // exact4F action and pinned private player context own presentation until
    // the original destructor returns; no replacement-body fallback is allowed.
    return installed&&action&&FullPlayerCopyContext(c,false)&&c.base==image&&c.body!=c.local&&
        Word(c.body+0x50)==c.id&&Word(c.body+0x36C)==action&&
        Word(action)==image+0xEAE690&&Word(action+4)==c.body&&(Word(action+0x18)&0xff0000)==0x4f0000;
}
using SelectFn=uint32_t(__thiscall*)(void*,void*,uint32_t,uint32_t);
SelectFn originalSelect=nullptr;
uint32_t __fastcall Select(void* selector,void*,void* victim,uint32_t kind,uint32_t direction){
    const auto caller=reinterpret_cast<uintptr_t>(_ReturnAddress())-image;
    // Begin already ran original2E3960/2E44E0 under the same native execution
    // fence and validated the chosen candidate. No invalid sentinel may reach
    // native2DC310, which dereferences its descriptor without a null check.
    uint32_t selected=0;
    if(NpcPairedNativeSelectAlien(reinterpret_cast<uintptr_t>(selector),reinterpret_cast<uintptr_t>(victim),caller,kind,direction,selected))return selected;
    return originalSelect(selector,victim,kind,direction);
}
using FadeFn=void(__thiscall*)(void*);
FadeFn originalFade=nullptr;
void __fastcall Fade(void* action,void*){if(!RemoteVictim(reinterpret_cast<uintptr_t>(action)))originalFade(action);}
using CallbackFn=void(__thiscall*)(void*,uint32_t);
CallbackFn originalCallback=nullptr;uint32_t killedWord=0;
void __fastcall Callback(void* action,void*,uint32_t event){
    const auto at=reinterpret_cast<uintptr_t>(action);const auto serial=uint8_t(Word(at+0x18)>>8);
    // The last frame is kept (game/alien_kill.h): retail would finish the victim here, let go of the pair's common place (2559A0, 295540: the body slid 1.5 m) and
    // send the Alien on (+E6). The copy's death is its own game's affair, and so is the end of the grab.
    const auto body=Word(at+4);
    if(event==killedWord&&alien_kill::Keeps(Config::Get().npcKillToTheEnd,{RemoteVictim(at),spectate_gate::Shielded(body),(Word(body+0x33C)&0xffff)!=0},static_cast<uint8_t*>(action)[8],uint8_t(Word(Word(at+0xB0)+8)))){
        AIMP_INFO("npc paired: the kill of the partner's copy %08X has played; it keeps the last pose until the Alien lets go",unsigned(body));return;}
    const auto token=NpcPairedNativeAlienTerminalBegin(at,serial,false);
    originalCallback(action,event);
    // Observe the original graph callback's completion; never send a graph
    // event or claim that receiving an End packet advanced native animation.
    NpcPairedNativeAlienTerminalEnd(token,at,serial,false);
}
using CancelFn=void(__thiscall*)(void*);
CancelFn originalCancel=nullptr;
void __fastcall Cancel(void* action,void*){
    const auto at=reinterpret_cast<uintptr_t>(action);const auto serial=uint8_t(Word(at+0x18)>>8);
    const auto token=NpcPairedNativeAlienTerminalBegin(at,serial,true);
    originalCancel(action);
    NpcPairedNativeAlienTerminalEnd(token,at,serial,true);
}
// Twin only (twin-alien-variant:<n>): which of its ten kills the Alien takes hold with. 262670 asks 2FB3D0 (against a victim beyond help) and else 310CA0, both
// by the room behind the victim, on each machine for itself.
std::atomic<int> wantedVariant{-1};
uint32_t Wanted(void* selector,uint32_t chosen){
    const int n=wantedVariant.load(std::memory_order_relaxed);if(n<0)return chosen;
    const auto at=reinterpret_cast<uintptr_t>(selector);const uint32_t table=Word(at+0x1C0),entries=table?Word(table+4):0,count=table?Word(table+8):0;
    if(!entries||uint32_t(n)>=count)return chosen;
    AIMP_INFO("npc paired: twin: the Alien takes variant %d (kind %u) instead of kind %u",n,Word(entries+n*0x84+8),chosen?Word(chosen+8):99u);return entries+n*0x84;}
using VariantFn=uint32_t(__thiscall*)(void*,uint32_t,uint32_t,uint32_t,uint32_t);VariantFn originalLastVariant=nullptr,originalVariant=nullptr;
uint32_t __fastcall LastVariant(void* self,void*,uint32_t a,uint32_t b,uint32_t c,uint32_t d){return Wanted(self,originalLastVariant(self,a,b,c,d));}
uint32_t __fastcall ChooseVariant(void* self,void*,uint32_t a,uint32_t b,uint32_t c,uint32_t d){return Wanted(self,originalVariant(self,a,b,c,d));}
using BeginFn=void(__stdcall*)(void*,void*,uint32_t*,uint32_t);
BeginFn originalBegin=nullptr;
void __stdcall Begin(void* actor,void* victim,uint32_t* result,uint32_t kind){
    const auto beganAt=GetTickCount();originalBegin(actor,victim,result,kind);
    NpcPairedNativeSourceStarted(reinterpret_cast<uintptr_t>(actor),beganAt);
}
struct Gate {uintptr_t rva,skip;uint8_t prefix[8];unsigned size;void* original=nullptr;};
Gate gates[]={
    // Native actor flags, graph setup, rotation and death calls remain original.
    {0x275F53,0x275F5E,{0xA1,0,0,0,0,0x88,0x98,0xA8},8},
    {0x275FCE,0x276005,{0x8B,0x4E,0x04,0x8B,0x81,0x1C,0x03,0},8},
    {0x276327,0x276334,{0x8B,0x0D,0,0,0,0,0x6A,0x0B},8},
    {0x276351,0x27635E,{0xA1,0,0,0,0,0x8B,0x48,0x44},8},
    {0x276368,0x2763AA,{0x8B,0x15,0,0,0,0,0x8B,0x4A},8},
    {0x25B67D,0x25B68A,{0x8B,0x0D,0,0,0,0,0x6A,0x0C},8},
    {0x25B74C,0x25B759,{0x8B,0x0D,0,0,0,0,0xC6,0x81},8},
    {0x25B76F,0x25B7A9,{0x8B,0x15,0,0,0,0,0x8B,0x4A},8},
    {0x255AB5,0x255B23,{0x8B,0x46,0x04,0x8B,0x80,0x1C,0x03,0},8},
    // Begin before the native argument push: skipped calls leave ESP intact.
    {0x27630F,0x27631B,{0x8B,0x56,0x68,0x8B,0x4E,0x04,0x52,0xE8},8},
    {0x255B70,0x255B7C,{0x8B,0x4E,0x68,0x51,0x8B,0x4E,0x04,0xE8},8},
    {0x25B30A,0x25B316,{0x8B,0x46,0x04,0x8B,0x4E,0x44,0x50,0xE8},8}
};
uintptr_t __stdcall Choose(uintptr_t action,unsigned site){
    const bool skip=site>=9?installed&&NativeHealthSyncSuppress(Word(action+(site==11?0x44:4))+0x320):RemoteVictim(action);
    return skip?image+gates[site].skip:reinterpret_cast<uintptr_t>(gates[site].original);
}
// Preserve native flags, registers, x87/SSE state and stack. ESI remains the
// action at every listed site. RET consumes only our private target slot.
#define ALIEN_GATE(Name,Index) __declspec(naked) void Name(){ \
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
ALIEN_GATE(EntryInventory,0)
ALIEN_GATE(EntryCamera,1)
ALIEN_GATE(EntryEvent,2)
ALIEN_GATE(EntryLocalInventory,3)
ALIEN_GATE(EntryUi,4)
ALIEN_GATE(ExitEvent,5)
ALIEN_GATE(ExitInventory,6)
ALIEN_GATE(ExitUiCamera,7)
ALIEN_GATE(CompletionLocalGame,8)
ALIEN_GATE(EntryDamage,9)
ALIEN_GATE(UpdateDamage,10)
ALIEN_GATE(ExitDamage,11)
#undef ALIEN_GATE
bool Match(uintptr_t at,const void* expected,size_t n){
    __try{return !std::memcmp(reinterpret_cast<void*>(at),expected,n);}
    __except(EXCEPTION_EXECUTE_HANDLER){return false;}}
}
bool AlienPairedNativeAvailable(){return installed;}
const char* AlienPairedNativeWant(int variant){if(!originalVariant)return "alien_variant_unavailable";wantedVariant=variant;return "alien_variant_set";}
bool AlienPairedNativeRefresh(uintptr_t selector,uintptr_t victim){
    if(!installed||!selector||!victim||Word(selector)!=image+0xECC330||Word(selector+0x1C8)!=0xffffffff)return false;
    originalSelect(reinterpret_cast<void*>(selector),reinterpret_cast<void*>(victim),5,15);return true;
}
bool AlienPairedNativeInstall(uintptr_t base){
    if(attempted)return installed&&image==base;attempted=true;image=base;if(!image)return false;
    const uint8_t select[]={0x8B,0x81,0xC8,0x01,0,0,0x83,0xF8,0xFF};
    const uint8_t fade[]={0x51,0x56,0x8B,0xF1,0x8B,0x46,0x04};
    const uint8_t callback[]={0x83,0xEC,0x1C,0x56,0x57};
    const uint8_t cancel[]={0x83,0xEC,0x24,0x53,0x55,0x56,0x8B,0xF1};
    const uint8_t begin[]={0x83,0xEC,0x24,0x53,0x55,0x56,0x8B,0x74,0x24,0x34};
    if(!Match(base+0x310C60,select,sizeof(select))||!Match(base+0x249FA0,fade,sizeof(fade))||!Match(base+0x2658E0,callback,sizeof(callback))||
       !Match(base+0x2555C0,cancel,sizeof(cancel))||!Match(base+0x2DC310,begin,sizeof(begin)))return false;
    for(auto& gate:gates){
        uint8_t expected[8];std::memcpy(expected,gate.prefix,8);
        const uintptr_t global=(gate.rva==0x275F53||gate.rva==0x25B74C)?0x1366A2C:
            (gate.rva==0x276327||gate.rva==0x25B67D)?0x12ED2FC:0x12F0C88;
        if(expected[0]==0xA1){const auto address=uint32_t(base+global);std::memcpy(expected+1,&address,4);}
        else if(expected[0]==0x8B&&(expected[1]==0x0D||expected[1]==0x15)){const auto address=uint32_t(base+global);std::memcpy(expected+2,&address,4);}
        if(!Match(base+gate.rva,expected,gate.size))return false;
    }
    void* entries[]={reinterpret_cast<void*>(&EntryInventory),reinterpret_cast<void*>(&EntryCamera),reinterpret_cast<void*>(&EntryEvent),
        reinterpret_cast<void*>(&EntryLocalInventory),reinterpret_cast<void*>(&EntryUi),reinterpret_cast<void*>(&ExitEvent),
        reinterpret_cast<void*>(&ExitInventory),reinterpret_cast<void*>(&ExitUiCamera),reinterpret_cast<void*>(&CompletionLocalGame),
        reinterpret_cast<void*>(&EntryDamage),reinterpret_cast<void*>(&UpdateDamage),reinterpret_cast<void*>(&ExitDamage)};
    for(unsigned i=0;i<std::size(gates);++i)if(!HookFunction(reinterpret_cast<void*>(base+gates[i].rva),entries[i],&gates[i].original))return false;
    if(!HookFunction(reinterpret_cast<void*>(base+0x249FA0),reinterpret_cast<void*>(&Fade),reinterpret_cast<void**>(&originalFade))||
       !HookFunction(reinterpret_cast<void*>(base+0x2658E0),reinterpret_cast<void*>(&Callback),reinterpret_cast<void**>(&originalCallback))||
       !HookFunction(reinterpret_cast<void*>(base+0x2555C0),reinterpret_cast<void*>(&Cancel),reinterpret_cast<void**>(&originalCancel))||
       !HookFunction(reinterpret_cast<void*>(base+0x2DC310),reinterpret_cast<void*>(&Begin),reinterpret_cast<void**>(&originalBegin))||
       !HookFunction(reinterpret_cast<void*>(base+0x310C60),reinterpret_cast<void*>(&Select),reinterpret_cast<void**>(&originalSelect)))return false;
    if(twin::Active()){const uint8_t last[]={0x51,0x8B,0x54,0x24,0x10,0x0F,0x57,0xC0},choose[]={0x56,0x8B,0xF1,0x8B,0x4C,0x24,0x08,0x8B,0x01};
        if(Match(base+0x2FB3D0,last,sizeof(last))&&Match(base+0x310CA0,choose,sizeof(choose))){
            HookFunction(reinterpret_cast<void*>(base+0x2FB3D0),reinterpret_cast<void*>(&LastVariant),reinterpret_cast<void**>(&originalLastVariant));
            HookFunction(reinterpret_cast<void*>(base+0x310CA0),reinterpret_cast<void*>(&ChooseVariant),reinterpret_cast<void**>(&originalVariant));}}
    using NameFn=uint32_t(__cdecl*)(const char*);killedWord=reinterpret_cast<NameFn>(base+0x2E70)(reinterpret_cast<const char*>(base+0xEAEA40));   // "CHARACTER_KILLED", as at 2658EC
    installed=true;AIMP_INFO("Alien paired: native selector and exact remote4F presentation gates installed; original action/death/cleanup retained");return true;
}
}
