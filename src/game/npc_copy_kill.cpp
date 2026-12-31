#include "game/npc_copy_kill.h"
#include "game/clone_player_attack.h"
#include "game/full_player_equipment.h"
#include "game/npc_paired_native.h"
#include "game/npc_attack_pacing.h"
#include "core/hooks.h"
#include "core/log.h"
#include <windows.h>
#include <atomic>
#include <cstdio>
#include <cstring>

namespace aimp { namespace {
// Retail dde66521..., RVAs. The host's Joes against the host's copy of the
// client.
constexpr uintptr_t Refresh310DE0=0x310DE0,Reset2F3FB0=0x2F3FB0,HitEvent26DA90=0x26DA90;
constexpr uintptr_t SelectReturn=0x2DC35C; // 2DC310: call [selector vt+24] (select 2D63D0)
uintptr_t base=0;
bool attempted=false,refreshHook=false,hitHook=false,selectSite=false;
using RefreshFn=uint32_t(__thiscall*)(void*);
using ResetFn=void(__thiscall*)(void*);
using HitEventFn=void(__thiscall*)(void*,void*,void*,void*);   // 26DA90 ends in ret 0C
RefreshFn originalRefresh=nullptr;
HitEventFn originalHitEvent=nullptr;
std::atomic<unsigned> resets{0},resetFaults{0},remaps{0},killsKept{0},stamps{0},windowedHits{0},logged{0};
std::atomic<uint32_t> lastResetActor{0},lastResetHp{0},lastRemapActor{0},lastRemapFrom{0},lastRemapTo{0};

bool Copy(uintptr_t at,void* out,size_t n){
    if(!at)return false;
    __try{std::memcpy(out,reinterpret_cast<const void*>(at),n);return true;}
    __except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
uint32_t Word(uintptr_t at){uint32_t v=0;Copy(at,&v,4);return v;}
uint8_t Byte(uintptr_t at){uint8_t v=0;Copy(at,&v,1);return v;}
bool Signature(uintptr_t rva,const uint8_t* bytes,size_t n){uint8_t got[24]{};return n<=sizeof(got)&&Copy(base+rva,got,n)&&!std::memcmp(got,bytes,n);}
bool LogBudget(){return logged.fetch_add(1)<64;}
int Threshold(uintptr_t owner){return int16_t(Word(Word(owner+0x1154)+0x2B0)&0xFFFF);}
bool CurrentCopy(npc_copy_kill::Copy& out){
    out={};FullPlayerNativeContext c;
    if(!base||!FullPlayerCopyContext(c,false)||c.base!=base||!c.body)return false;
    out.body=c.body;out.pair[0]=Word(c.body+0x54);out.pair[1]=Word(c.body+0x58);
    return out.pair[0]&&out.pair[1];
}
// Retail 2F3FB0 (thiscall selector), the step 310DE0 takes for the local
// player: 3 below the threshold, else 2 (40D740 is false for the kind-0 copy).
bool ResetCall(uintptr_t selector){
    __try{reinterpret_cast<ResetFn>(base+Reset2F3FB0)(reinterpret_cast<void*>(selector));return true;}
    __except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
// The two writes of 26DA90's local-player branch (26DB64, 26DB72).
bool StampCall(uintptr_t director,float now){
    __try{*reinterpret_cast<volatile uint32_t*>(director+0xF8)=0;*reinterpret_cast<volatile float*>(director+0xF4)=now;return true;}
    __except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
// 310DE0 (thiscall selector, AL), from the selector update 31E120. Retail's
// own revert sits at its top, before the refresh that reads the mode, so the
// copy's revert runs just before the original.
uint32_t __fastcall Refresh(void* self,void*){
    const auto selector=reinterpret_cast<uintptr_t>(self);
    npc_copy_kill::Copy copy;
    if(!resetFaults&&Word(selector+0x81C)==3&&CurrentCopy(copy)&&npc_copy_kill::KillModeResetDue(base,selector,copy,Byte,Word)){
        const auto owner=Word(Word(selector+4)+0x128),hp=Word(copy.body+0x33C)&0xFFFF;
        if(!ResetCall(selector)){++resetFaults;AIMP_WARN("npc copy kill: native 2F3FB0 faulted for Joe %u; copy kill-mode revert off",Word(owner+0x50));}
        else{
            ++resets;lastResetActor=Word(owner+0x50);lastResetHp=hp;
            if(LogBudget())AIMP_INFO("npc copy kill: Joe %u left kill mode for the copy (HP %u above %d): native 2F3FB0 -> mode %u",
                Word(owner+0x50),hp,Threshold(owner),Word(selector+0x81C));
        }
    }
    return originalRefresh(self);
}
// 26DA90 (thiscall hit-victim action, event), vtable EADF28 slot 8.
// Three arguments: declared with one until 0.10.14, the detour returned 8 bytes off, into its caller's second argument. The host's game died whenever a
// Joe struck a player out of its swing (c0000005/8).
void __fastcall HitEvent(void* self,void*,void* event,void* second,void* third){
    const auto action=reinterpret_cast<uintptr_t>(self),victim=Word(action+4);
    npc_copy_kill::Copy copy;
    const bool candidate=victim&&CurrentCopy(copy)&&victim==copy.body;
    const bool copyLocal=candidate&&Byte(Word(victim+0x64)+0x1F)!=0; // inside its ownership window
    const auto e=reinterpret_cast<uintptr_t>(event),id=Word(base+npc_copy_kill::MeleeHitEvent);
    const bool melee=candidate&&id&&Word(e+8)==id&&Word(action)==base+npc_copy_kill::HitVictimVt;
    // Per-player pacing (npc_attack_pacing.h): the copy's own window and
    // grapple clock take the hit; a windowed run's real-director write is put back.
    const auto before=melee&&copyLocal?NpcAttackPacingSnapshot():npc_attack_pacing::DirectorSnapshot{};
    originalHitEvent(self,event,second,third);
    if(!candidate)return;
    if(melee&&NpcAttackPacingCopyHit(action,e,before,copyLocal)){if(copyLocal)++windowedHits;return;}
    if(copyLocal){if(id&&Word(e+8)==id)++windowedHits;return;} // retail's local branch ran
    if(!npc_copy_kill::GrappleClockStampDue(base,action,e,copy.body,copyLocal,Byte,Word))return;
    double clock=0;const auto director=Word(Word(base+0x12F0C88)+0x5C);
    if(!director||!Copy(base+0x12410A8,&clock,8)||!StampCall(director,static_cast<float>(clock)))return;
    ++stamps;
    if(LogBudget())AIMP_INFO("npc copy kill: melee hit on the copy by actor %u stamped the director grapple clock (F4=%.2f F8=0)",
        Word(Word(action+0x68)+0x50),clock);
}
}

void NpcCopyKillInstall(){
    if(attempted)return;attempted=true;
    base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    // 310DE0: push -1; push SEH D2C2E8 (relocated); mov eax,fs:[0] ... and its
    // local-player revert: 310E26 cmp [esi+81C],3; 310E4E cmp [ecx+1F],0; je;
    // 310E7A call 2F3FB0. 2F3FB0: push esi; mov esi,ecx; mov eax,[esi+4];
    // mov eax,[eax+128]; mov ecx,[eax+64]; mov eax,[ecx+4]; cmp eax,2.
    const uint8_t refresh[]={0x64,0xA1,0,0,0,0,0x50,0x64,0x89,0x25,0,0,0,0,0x51,0x56,0x8B,0xF1};
    const uint8_t mode[]={0x83,0xBE,0x1C,0x08,0,0,0x03,0x75,0x50},local[]={0x80,0x79,0x1F,0x00,0x74,0x2B};
    const uint8_t revert[]={0xE8,0x31,0x31,0xFE,0xFF};
    const uint8_t reset[]={0x56,0x8B,0xF1,0x8B,0x46,0x04,0x8B,0x80,0x28,0x01,0,0,0x8B,0x48,0x64,0x8B,0x41,0x04,0x83,0xF8,0x02};
    if(Byte(base+Refresh310DE0)==0x6A&&Byte(base+Refresh310DE0+1)==0xFF&&Byte(base+Refresh310DE0+2)==0x68&&
       Word(base+Refresh310DE0+3)==base+0xD2C2E8&&Signature(0x310DE7,refresh,sizeof(refresh))&&
       Signature(0x310E26,mode,sizeof(mode))&&Signature(0x310E4E,local,sizeof(local))&&Signature(0x310E7A,revert,sizeof(revert))&&
       Signature(Reset2F3FB0,reset,sizeof(reset)))
        refreshHook=HookFunction(reinterpret_cast<void*>(base+Refresh310DE0),reinterpret_cast<void*>(&Refresh),reinterpret_cast<void**>(&originalRefresh));
    // 26DA90 = EADF28 slot 8: sub esp,34; test byte [12B0C90],1 (relocated);
    // 26DAF8 cmp [12B0C88],eax (the event id); 26DB64 mov [eax+F8],0;
    // 26DB72 movss [eax+F4],xmm0.
    const uint8_t stampF8[]={0xC7,0x80,0xF8,0,0,0,0,0,0,0},stampF4[]={0xF3,0x0F,0x11,0x80,0xF4,0,0,0};
    if(Word(base+0xEADF30)==base+HitEvent26DA90&&Byte(base+HitEvent26DA90)==0x83&&Byte(base+HitEvent26DA90+1)==0xEC&&
       Byte(base+HitEvent26DA90+2)==0x34&&Byte(base+HitEvent26DA90+3)==0xF6&&Byte(base+HitEvent26DA90+4)==0x05&&
       Word(base+HitEvent26DA90+5)==base+0x12B0C90&&Byte(base+0x26DAF8)==0x39&&Byte(base+0x26DAF9)==0x05&&
       Word(base+0x26DAFA)==base+npc_copy_kill::MeleeHitEvent&&Signature(0x26DB64,stampF8,sizeof(stampF8))&&
       Signature(0x26DB72,stampF4,sizeof(stampF4)))
        hitHook=HookFunction(reinterpret_cast<void*>(base+HitEvent26DA90),reinterpret_cast<void*>(&HitEvent),reinterpret_cast<void**>(&originalHitEvent));
    // 2DC358: mov ecx,ebp; call edx (select); 2DC35C: mov edx,[ebp]; mov edx,[edx+34].
    // The 2D63D0 detour itself is clone_player_attack.cpp's (installed before us).
    const uint8_t site[]={0x8B,0xCD,0xFF,0xD2,0x8B,0x55,0x00,0x8B,0x52,0x34};
    selectSite=ClonePlayerAttackSelectorReady()&&Signature(SelectReturn-4,site,sizeof(site));
    AIMP_INFO("npc copy kill: kill-mode revert 310DE0=%d, grapple clock 26DA90=%d, kill->grapple at 2D63D0 from 2DC35C=%d (host Joes vs the copy)",
        refreshHook,hitHook,selectSite);
}
uint32_t NpcCopyKillSelect(uintptr_t selector,uintptr_t victim,uintptr_t callerRva,uint32_t kind,uint32_t directions,uint32_t choice){
    // 2DC310's select for the attack node's grapple request (317E7E: kind 1).
    if(!selectSite||callerRva!=SelectReturn||kind!=1)return choice;
    npc_copy_kill::Copy copy;
    if(!CurrentCopy(copy)||victim!=copy.body)return choice;
    // A kind-7 heavy Joe's grab is not replicated (npc_kind.h): only Androids.
    const auto owner=npc_copy_kill::SimulatedOwner(base,selector,Byte,Word);
    if(!owner||Word(Word(owner+0x64)+4)!=2)return choice;
    const auto table=Word(selector+0x818),index=choice&0xFFFF;
    if(!table||index>=Byte(selector+0x800)||Word(table+index*0x74+8)!=2)return choice;
    const unsigned grapple=NpcPairedNativeAvailable()?
        npc_copy_kill::GrappleForKill(base,selector,index,directions,Byte,Word):npc_copy_kill::NoGrapple;
    const auto id=Word(owner+0x50);
    if(grapple==npc_copy_kill::NoGrapple){
        ++killsKept;
        if(LogBudget())AIMP_INFO("npc copy kill: Joe %u kill descriptor %u against the copy (HP %u) kept: no eligible replicated grapple",
            id,index,Word(copy.body+0x33C)&0xFFFF);
        return choice;
    }
    ++remaps;lastRemapActor=id;lastRemapFrom=index;lastRemapTo=grapple;
    if(LogBudget())AIMP_INFO("npc copy kill: Joe %u kill descriptor %u against the copy (HP %u, mode %u) -> grapple %u (replicated, escapable)",
        id,index,Word(copy.body+0x33C)&0xFFFF,Word(selector+0x81C),grapple);
    return grapple;
}
std::string NpcCopyKillJson(){
    char out[448];
    _snprintf_s(out,sizeof(out),_TRUNCATE,
        "{\"refreshHook\":%s,\"hitHook\":%s,\"selectSite\":%s,\"resets\":%u,\"resetFaults\":%u,\"remaps\":%u,\"killsKept\":%u,"
        "\"clockStamps\":%u,\"windowedHits\":%u,\"lastReset\":{\"actor\":%u,\"hp\":%u},\"lastRemap\":{\"actor\":%u,\"from\":%u,\"to\":%u}}",
        refreshHook?"true":"false",hitHook?"true":"false",selectSite?"true":"false",resets.load(),resetFaults.load(),remaps.load(),
        killsKept.load(),stamps.load(),windowedHits.load(),lastResetActor.load(),lastResetHp.load(),lastRemapActor.load(),
        lastRemapFrom.load(),lastRemapTo.load());
    return out;
}
}
