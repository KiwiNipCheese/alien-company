#include "game/copy_weapon_gate.h"
#include "core/config.h"
#include "core/hooks.h"
#include "core/log.h"
#include "game/full_player_copy.h"
#include "game/full_player_paired.h"
#include <windows.h>
#include <atomic>
#include <cstdio>
#include <cstring>
namespace aimp { namespace {
constexpr uintptr_t kSwing=0x3D8790,kStow=0x3D5C10,kBack=0x3D8920,kDrawJack=0x3D7930;
using DrawJack=void(__thiscall*)(void*);
uintptr_t image=0;void* original[3]{};bool installed=false;
std::atomic<uint32_t> drawn{0},left{0},passed{0},own{0},noJack{0},lastCaller{0},ownSwings{0},copySwings{0};
uint32_t Word(uintptr_t at){uint32_t v=0;__try{v=*reinterpret_cast<const uint32_t*>(at);}__except(EXCEPTION_EXECUTE_HANDLER){v=0;}return v;}
void Put(uintptr_t at,uint32_t v){__try{*reinterpret_cast<uint32_t*>(at)=v;}__except(EXCEPTION_EXECUTE_HANDLER){}}

// pushad: edi 0, esi 4, ebp 8, esp 12, ebx 16, edx 20, ecx 24, eax 28; flags 32, return address 36. 1: the original is not called.
uint32_t __cdecl Decide(const uint32_t* frame,uint32_t which){
    FullPlayerNativeContext c;const uint32_t rva=uint32_t(frame[9]-image);
    if(!FullPlayerCopyContext(c,false)||c.base!=image||!copy_weapon::AskedByCopy(c.body,rva,frame[1],frame[0],Word)){++own;if(rva==copy_weapon::SwingReturn&&!which)++ownSwings;return 0;}
    lastCaller=rva;if(rva==copy_weapon::SwingReturn&&!which)++copySwings;
    if(!Config::Get().ownershipCopyWeaponGate){++passed;return 0;}
    if(which){++left;return 1;}
    const auto controller=Word(c.body+0x1100);
    if(!controller||Word(controller+0x1528)!=c.body||!Word(controller+4*2)){++noJack;return 1;}      // no jack yet: the swing goes on without one, as before
    const auto slot=Word(controller+0x150C);
    if(c.inventory&&copy_weapon::Remembers(int32_t(Word(c.inventory+0x3BC4)),slot))Put(c.inventory+0x3BC4,slot);
    reinterpret_cast<DrawJack>(image+kDrawJack)(reinterpret_cast<void*>(controller));
    if(++drawn==1)AIMP_INFO("copy weapon: the partner strikes (returns to %08X): its copy takes its own jack out, this player's hands stay as they are; first of this process",rva);
    return 1;
}
#define AIMP_COPY_WEAPON_GATE(name,index) __declspec(naked) void name(){ \
    __asm pushfd \
    __asm pushad \
    __asm mov eax,esp \
    __asm push index \
    __asm push eax \
    __asm call Decide \
    __asm add esp,8 \
    __asm mov [esp+28],eax \
    __asm popad \
    __asm popfd \
    __asm test eax,eax \
    __asm jnz refused \
    __asm jmp dword ptr [original+4*index] \
    __asm refused: \
    __asm ret }
AIMP_COPY_WEAPON_GATE(SwingGate,0)
AIMP_COPY_WEAPON_GATE(StowGate,1)
AIMP_COPY_WEAPON_GATE(BackGate,2)
#undef AIMP_COPY_WEAPON_GATE
}
void CopyWeaponGateInstall(uintptr_t base){
    if(installed)return;
    image=base;
    // mov eax,[12F0C88]; mov eax,[eax+8]; cmp dword [eax+84],0; then each its own way. The first operand is relocated.
    const uint8_t common[]={0x8B,0x40,0x08,0x83,0xB8,0x84,0,0,0,0};
    const uint8_t swing[]={0x76,0x3E,0x8B,0x90,0x80},stow[]={0x56,0x74,0x14,0x76,0x0C},back[]={0x56,0x8B,0xF1,0x74,0x0C};
    const uint8_t draw[]={0x55,0x56,0x8B,0xF1,0x8B,0x8E,0x28,0x15,0,0,0x66,0xC7,0x86,0xA1,0,0,0};
    const auto same=[&](uintptr_t rva,const uint8_t* tail){__try{const auto* p=reinterpret_cast<const uint8_t*>(base+rva);
        return p[0]==0xA1&&Word(base+rva+1)==base+0x12F0C88&&!std::memcmp(p+5,common,sizeof(common))&&!std::memcmp(p+15,tail,5);}__except(EXCEPTION_EXECUTE_HANDLER){return false;}};
    bool ok=same(kSwing,swing)&&same(kStow,stow)&&same(kBack,back);
    __try{ok=ok&&!std::memcmp(reinterpret_cast<const void*>(base+kDrawJack),draw,sizeof(draw));}__except(EXCEPTION_EXECUTE_HANDLER){ok=false;}
    installed=ok&&HookFunction(reinterpret_cast<void*>(base+kSwing),reinterpret_cast<void*>(&SwingGate),&original[0])&&
        HookFunction(reinterpret_cast<void*>(base+kStow),reinterpret_cast<void*>(&StowGate),&original[1])&&
        HookFunction(reinterpret_cast<void*>(base+kBack),reinterpret_cast<void*>(&BackGate),&original[2]);
    if(!installed)AIMP_WARN("copy weapon: native signature mismatch at 3D8790/3D5C10/3D8920; the partner's swings can change this player's weapon");
    else AIMP_INFO("copy weapon: gate installed at 3D8790/3D5C10/3D8920, on=%d",int(Config::Get().ownershipCopyWeaponGate));
}
std::string CopyWeaponGateJson(){
    char row[280];_snprintf_s(row,sizeof(row),_TRUNCATE,"{\"installed\":%s,\"on\":%s,\"drawn\":%u,\"left\":%u,\"passed\":%u,\"own\":%u,\"noJack\":%u,\"ownSwings\":%u,\"copySwings\":%u,\"lastCaller\":\"%08X\"}",
        installed?"true":"false",Config::Get().ownershipCopyWeaponGate?"true":"false",drawn.load(),left.load(),passed.load(),own.load(),noJack.load(),ownSwings.load(),copySwings.load(),lastCaller.load());
    return row;
}
}
