#include "game/remote_equipment.h"
#include "game/npc_position_native.h"
#include "game/character_spawn.h"
#include <windows.h>
#include <cstring>

namespace aimp::remote_equipment {
namespace {
bool Read(uintptr_t at,uint32_t* out){
    if(!at||at>0xfffffffbULL)return false;
    __try{std::memcpy(out,reinterpret_cast<void*>(at),4);return true;}
    __except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
uint32_t Word(uintptr_t at){uint32_t n=0;Read(at,&n);return n;}
bool Signature(uintptr_t at){
    // Complete public native give operation: thiscall equipment manager,
    // body*, logical pair*, holstered; RET12. No copied receiver context.
    const uint8_t code[]={0x83,0xec,0x10,0x8b,0x44,0x24,0x18,0x8b,0x10,0x8b,0x40,0x04,
        0x89,0x14,0x24,0x8b,0x54,0x24,0x14,0x89,0x44,0x24,0x04,0x8b,0x42,0x50,
        0x8a,0x54,0x24,0x1c,0x89,0x44,0x24,0x08,0x6a,0x00,0x8d,0x44,0x24,0x04,
        0x50,0x83,0xc1,0x20,0x88,0x54,0x24,0x14,0xe8,0xfb,0x2e,0xff,0xff,
        0x83,0xc4,0x10,0xc2,0x0c,0x00};
    __try{return std::memcmp(reinterpret_cast<void*>(at),code,sizeof(code))==0;}
    __except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
}
Result NativeApplyInTriggerPhase(uintptr_t module,void* scriptManager,unsigned mode,
        const Context& c,const Actor& a,const Weapon& w){
    // This adapter is prepared but intentionally has no production/local
    // producer yet. A borrowed player/level weapon is not an independent lease.
    if(mode==1||mode==2||module!=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr))||
       module!=c.base||CharacterSpawnGeneration()!=c.generation||
       !NpcPositionScopeMatches()||!Signature(module+0x3A3040))return Result::InvalidContext;
    auto* critical=reinterpret_cast<CRITICAL_SECTION*>(module+0x134EF48);
    EnterCriticalSection(critical);
    Result result=Result::InvalidContext;
    const auto manager=Word(module+0x12F0DE8);
    if(manager&&Word(module+0x134EF40)==reinterpret_cast<uintptr_t>(scriptManager)&&
       CharacterSpawnGeneration()==c.generation&&npc_position_native::NativePlayer(module,Read)==c.player&&
       Word(manager+0x20)==module+0xEF4E9C&&Word(manager+0x24)==module+0xEF4E94){
        using Give=void(__thiscall*)(void*,void*,const uint32_t*,unsigned);
        const auto give=reinterpret_cast<Give>(module+0x3A3040);
        result=Apply(c,a,w,Read,[&](uint32_t body,const uint32_t* pair,bool holstered){
            give(reinterpret_cast<void*>(manager),reinterpret_cast<void*>(body),pair,holstered?1u:0u);
        });
        if(CharacterSpawnGeneration()!=c.generation)result=Result::SubmittedNotApplied;
    }
    LeaveCriticalSection(critical);
    return result;
}
}
