#include "game/checkpoint_control.h"
#include "core/code_signature.h"
#include "core/log.h"
#include "game/character_spawn.h"
#include "game/d3d11_hooks.h"
#include "game/player_baseline.h"
#include "game/player_swap.h"
#include "game/npc_position_native.h"
#include <windows.h>
#include <atomic>
#include <cstring>

namespace aimp { namespace {
constexpr uintptr_t World=0x12F0C88, Request=0x3A8F60;

bool faulted=false;
bool ReadWord(uintptr_t at,uintptr_t* out){
    __try{*out=*reinterpret_cast<const uintptr_t*>(at);return true;}
    __except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
uintptr_t Manager(uintptr_t base) {
    const auto world=*reinterpret_cast<uintptr_t*>(base+World);
    return world ? *reinterpret_cast<uintptr_t*>(world+0x78) : 0;
}
bool Supported(uintptr_t base) {
    // Full relocation-aware native request prologue, including its SEH handler, or this mod's own detour of it (own_load.cpp).
    const unsigned char bytes[]={0x6A,0xFF,0x68,0,0,0,0,0x64,0xA1,0,0,0,0,0x50,0x64,0x89,0x25,0,0,0,0,0x51,0x56};
    unsigned char prologue[sizeof(bytes)];
    code_signature::Relocate(prologue,bytes,sizeof(bytes),3,base,0xD32E48);
    const auto p=reinterpret_cast<const unsigned char*>(base+Request);
    return code_signature::MatchesHere(p,prologue,sizeof(prologue),base+Request);
}
CheckpointSnapshot Inspect(uintptr_t manager) {
    CheckpointSnapshot s{};
    if(!manager)return s;
    // Raw save-manager fields (game/checkpoint_state.h). busy stays the exact
    // native 77B630 predicate; activity separates a load from a save.
    auto& r=s.raw;
    r.state=*reinterpret_cast<uint32_t*>(manager+0x820);
    r.saveRequest=*reinterpret_cast<unsigned char*>(manager+0xAC0);
    r.saveConfirm=*reinterpret_cast<unsigned char*>(manager+0xAC1);
    r.progressionRequest=*reinterpret_cast<unsigned char*>(manager+0xAC8);
    r.progressionStatsRequest=*reinterpret_cast<unsigned char*>(manager+0xAC9);
    r.settingsRequest=*reinterpret_cast<unsigned char*>(manager+0xACA);
    r.refusedLoad=*reinterpret_cast<unsigned char*>(manager+0x404C);
    s.busy=checkpoint_state::Busy(r);
    s.activity=checkpoint_state::Classify(r);
    s.catalogReady=*reinterpret_cast<unsigned char*>(manager+0x824)!=0;
    s.pending=r.refusedLoad!=0;
    // +0xACE current slot (newest CHSV the catalog found at boot, then the
    // slot of every completed CHSV load or write: 7B2D50, 7B2730, 7B2BB0);
    // +0xAD2 the previous one.
    s.currentSlot=*reinterpret_cast<signed char*>(manager+0xACE);
    s.previousSlot=*reinterpret_cast<signed char*>(manager+0xAD2);
    s.valid=true;
    return s;
}
}
CheckpointSnapshot CheckpointRead() {
    const auto base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    __try {
        if(faulted || !Supported(base))return {};
        return Inspect(Manager(base));
    } __except(EXCEPTION_EXECUTE_HANDLER) {return {};}
}
namespace {std::atomic<uint32_t> enteredTogether{0};}
void CheckpointWorldEnteredTogether(uint32_t generation){enteredTogether=generation;}
bool CheckpointWorldReady(uint32_t generation){
    return CheckpointWorldSettled(generation,generation&&enteredTogether.load()==generation?roster_settle::Rule::Quick:roster_settle::Rule::Full);}
bool CheckpointWorldSettled(uint32_t generation,roster_settle::Rule rule){
    if(!generation||generation!=CharacterSpawnGeneration()||PlayerSwapSecondBody())return false;
    const auto checkpoint=CheckpointRead();
    if(!checkpoint.valid||checkpoint.busy||checkpoint.pending||!checkpoint.catalogReady)return false;
    const auto spawn=CharacterSpawnGetSnapshot();
    const auto base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    const auto body=player_baseline::Resolve(base,spawn.playerId,ReadWord,true);
    uintptr_t health=0;if(!body||!ReadWord(body+0x33C,&health)||!(health&0xffff))return false;
    // Load completion precedes the first NPC-channel tick in a fresh session.
    // Establish the same executable/archive proof capture requires here too.
    if(!NpcPositionScopeMatches())return false;
    // Any number of authored NPCs of any generic species (0 included). The
    // set must hold still for a moment, so the load's own creates are in.
    NpcPositionActor actors[18];const auto count=NpcPositionCapture(actors,18);
    for(unsigned i=0;i<count;++i)if(actors[i].generation!=generation)return false;
    uint64_t signature=1469598103934665603ULL^count;
    for(unsigned i=0;i<count;++i){signature=(signature^actors[i].leaf)*1099511628211ULL;signature=(signature^actors[i].parent)*1099511628211ULL;}
    static roster_settle::Tracker roster;
    if(!roster.Settled(signature,generation,GetTickCount(),D3D11FrameCount(),rule))return false;
    return generation==CharacterSpawnGeneration();
}
const char* CheckpointLoadCurrent() {
    const auto base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    __try {
        if(faulted || !Supported(base))return "unsupported_or_faulted_native_loader";
        const auto manager=Manager(base);
        const auto before=Inspect(manager);
        if(!before.valid)return "save_manager_not_ready";
        if(before.busy || before.pending)return "native_load_already_busy";
        if(before.catalogReady && before.currentSlot<0)return "no_current_checkpoint";
        if(manager!=Manager(base))return "save_manager_changed";
        // GAME_MENU::load_current_checkpoint -> world+0x78 -> thiscall request.
        // The callee takes the engine's own critical section and submits its
        // normal asynchronous save request. false skips the optional UI reset.
        // No save bytes, manager fields, key state, or arbitrary addresses written.
        using Load=void(__thiscall*)(void*,bool);
        reinterpret_cast<Load>(base+Request)(reinterpret_cast<void*>(manager),false);
        return "native_load_requested";
    } __except(EXCEPTION_EXECUTE_HANDLER) {
        faulted=true;
        return "native_loader_fault_restart_required";
    }
}
const char* CheckpointLoadSlot(unsigned slot) {
    const auto base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    __try {
        const auto entry=reinterpret_cast<const unsigned char*>(base+0x39AED0);
        const unsigned char tail[]={0x64,0xA1,0,0,0,0,0x50,0x64,0x89,0x25,0,0,0,0,0x81,0xEC,0x84,0,0,0,0x56};
        if(faulted || !Supported(base) || entry[0]!=0x6A || entry[1]!=0xFF || entry[2]!=0x68 ||
           *reinterpret_cast<const uintptr_t*>(entry+3)!=base+0xD2DECB || memcmp(entry+7,tail,sizeof(tail)))
            return "unsupported_or_faulted_native_loader";
        // CHSV00/CHSV01 are the native current/previous pair (+0xACE/+0xAD2).
        if(slot>1)return "unsupported_checkpoint_slot";
        const auto manager=Manager(base);
        const auto before=Inspect(manager);
        if(!before.valid || !before.catalogReady)return "save_manager_not_ready";
        if(before.busy || before.pending)return "native_load_already_busy";
        if(manager!=Manager(base))return "save_manager_changed";
        // Native current/previous checkpoint loaders both call this method.
        // It formats CHSV%02u and queues the normal Steam save read under the
        // native critical section. Explicit slots also work before the frontend
        // has enumerated its Continue menu; that menu's currentSlot can be -1.
        using Load=void(__thiscall*)(void*,unsigned,bool);
        reinterpret_cast<Load>(base+0x39AED0)(reinterpret_cast<void*>(manager),slot,false);
        return "native_load_requested";
    } __except(EXCEPTION_EXECUTE_HANDLER) {
        faulted=true;
        return "native_loader_fault_restart_required";
    }
}
}
