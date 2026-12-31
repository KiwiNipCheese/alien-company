#include "game/npc_position_native.h"
#include "game/character_spawn.h"
#include "game/tech_comms_scope.h"
#include "core/log.h"
#include <windows.h>

namespace aimp {namespace {
// All addresses are RVAs for the hash-pinned retail executable. This module
// reads memory only; no reset/teleport routine is inferred safe for NPCs.
bool CopyWord(uintptr_t at,uint32_t* out){
    if(!at||at>0xfffffffbULL)return false;
    __try {std::memcpy(out,reinterpret_cast<void*>(at),4);return true;}
    __except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
bool scopeVerified=false;
}
bool NpcPositionScopeMatches(){
    if(scopeVerified)return true;
    scopeVerified=level_scope::MatchesInstalled(ModuleDir());
    return scopeVerified;
}
unsigned NpcPositionCapture(NpcPositionActor* out,unsigned capacity){
    // Scope proof is an explicit enable-time operation, never per-frame I/O.
    if(!scopeVerified||!out||!capacity)return 0;
    const auto generation=CharacterSpawnGeneration();if(!generation)return 0;
    const auto base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    const auto player=npc_position_native::NativePlayer(base,CopyWord);if(!player)return 0;
    NpcPositionActor captured[18]{};unsigned count=0;
    for(unsigned i=0;i<18;++i){
        NpcPositionActor actor;
        // Roster-free: any generic kind, identity derived from its script pair.
        if(npc_position_native::CaptureActor(base,base+0x1307A48+i*0xB0,generation,
            nullptr,0,CopyWord,actor)&&actor.body!=player)captured[count++]=actor;
    }
    if(generation!=CharacterSpawnGeneration()||player!=npc_position_native::NativePlayer(base,CopyWord))return 0;
    unsigned written=0;
    for(unsigned i=0;i<count&&written<capacity;++i){
        unsigned matches=0;
        for(unsigned k=0;k<count;++k)matches+=npc_position_native::SamePath(captured[i].path,captured[k].path);
        if(matches==1)out[written++]=captured[i];
    }
    return written;
}
}
