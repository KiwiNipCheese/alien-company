#include "game/full_player_damage.h"
#include "game/full_player_equipment.h"
#include "game/full_player_explosion.h"
#include "game/native_health_sync.h"
#include "game/spectate_gate.h"
#include "core/hooks.h"
#include "core/log.h"
#include <windows.h>
#include <cstring>
#include <atomic>
namespace aimp { namespace {
uintptr_t imageBase=0;
bool installed=false,attempted=false;
// Retail RVA3CAAC0 / preferred007CAAC0: ECX=embedded health component,
// nine four-byte stack arguments, RET24h. Keep opaque flags as raw words.
using Damage=void(__thiscall*)(void*,uint32_t,uintptr_t,uint32_t,uint32_t,
    uint32_t,uint32_t,uint32_t,uint32_t,uint32_t);
Damage original=nullptr;
std::atomic<unsigned> excluded{0};
bool Read(uintptr_t at,uint32_t* out){
    __try{std::memcpy(out,reinterpret_cast<void*>(at),4);return true;}
    __except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
void __fastcall ApplyDamage(void* self,void*,uint32_t amount,uintptr_t cause,
        uint32_t a,uint32_t b,uint32_t c,uint32_t d,uint32_t e,uint32_t f,uint32_t g){
    if(NativeHealthSyncSuppress(reinterpret_cast<uintptr_t>(self)))return;
    if(const auto victim=reinterpret_cast<uintptr_t>(self);victim>0x320&&spectate_gate::Shielded(victim-0x320))return; // down, or just back
    FullPlayerNativeContext context;
    if(installed&&!FullPlayerExplosionUnattributedDamage(reinterpret_cast<uintptr_t>(self),cause)&&FullPlayerCopyContext(context,false)&&
       FullPlayerFriendlyDamage(context.base,context.body,context.id,context.local,
           context.localId,reinterpret_cast<uintptr_t>(self),cause,amount,Read)){
        const auto count=++excluded;
        if(count<=8||(count&255)==0)
            AIMP_INFO("full-player no-PvP: excluded direct damage generation=%u victim=%08X cause=%08X amount=%u count=%u thread=%lu",
                context.generation,reinterpret_cast<uintptr_t>(self)-0x320,cause,amount&0xFFFF,count,GetCurrentThreadId());
        return; // Before scaling, reactions, health, death or faction publication.
    }
    original(self,amount,cause,a,b,c,d,e,f,g);
}
}
bool FullPlayerDamageInstall(uintptr_t base){
    if(installed)return imageBase==base;
    if(attempted)return false;
    const uint8_t prefix[]={0x64,0xA1,0,0,0,0,0x6A,0xFF};
    __try{if(std::memcmp(reinterpret_cast<void*>(base+0x3CAAC0),prefix,sizeof(prefix)))return false;}
    __except(EXCEPTION_EXECUTE_HANDLER){return false;}
    attempted=true;imageBase=base;
    installed=HookFunction(reinterpret_cast<void*>(base+0x3CAAC0),
        reinterpret_cast<void*>(&ApplyDamage),reinterpret_cast<void**>(&original));
    AIMP_INFO("full-player no-PvP: hook=%d damageRva=3CAAC0 base=%08X; exact local/clone causes only, NPC/environment unchanged",installed,base);
    return installed;
}
}
