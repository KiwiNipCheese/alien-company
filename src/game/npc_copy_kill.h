#pragma once
#include <cstdint>
#include <string>
// Joes against the host's copy of the client.
// Retail AI.exe dde66521..., RVAs. Read8/Read32 return 0 for unreadable memory.
//
// Android attack selector (body+34B4, vtable ECC390): target pair +810/+814,
// attack mode +81C (1 hit, 2 grapple, 3 kill), descriptor count byte +800,
// table +818 (stride 74: kind +8, victims +C, variant byte +10, directions
// byte +12, weight +14), forced index +820, entry flags +64+i*50 (bit1
// eligible). Owner [[selector+4]+128]; kill threshold short [owner+1154]+2B0.
namespace aimp { namespace npc_copy_kill {
constexpr uint32_t SelectorVt=0xECC390,CharacterVt=0xEF5D80,HitVictimVt=0xEADF28;
constexpr uint32_t MeleeHitEvent=0x12B0C88; // 26DA90's "screen_effect_melee_hit" id
constexpr unsigned NoGrapple=0xFFFFFFFFu;
struct Copy {uintptr_t body=0;uint32_t pair[2]{};};

// The selector's owner when it is an Android (kind 2, or the heavy kind 7
// that shares 2F3FB0) simulated by this process (spec+1F: the host's Joes).
template<class Read8,class Read32>
uintptr_t SimulatedOwner(uintptr_t base,uintptr_t selector,Read8 byte,Read32 word){
    if(!selector||word(selector)!=base+SelectorVt)return 0;
    const uintptr_t context=word(selector+4),owner=context?word(context+0x128):0,spec=owner?word(owner+0x64):0;
    if(!owner||word(owner)!=base+CharacterVt||!spec||!byte(spec+0x1F)||word(owner+0x34B4)!=selector)return 0;
    const uint32_t kind=word(spec+4);
    return kind==2||kind==7?owner:0;
}

// 310DE0 (310E26-310E7A) reverts kill mode through 2F3FB0 once its target
// healed above the threshold, but only for a target with spec+1C && spec+1F:
// a Joe that once saw the copy below 80 HP keeps kill mode for good. True
// when that same revert is due for the copy (outside its ownership window).
template<class Read8,class Read32>
bool KillModeResetDue(uintptr_t base,uintptr_t selector,const Copy& copy,Read8 byte,Read32 word){
    if(!copy.body||!copy.pair[0]||!copy.pair[1]||word(selector+0x81C)!=3||
       word(selector+0x810)!=copy.pair[0]||word(selector+0x814)!=copy.pair[1])return false;
    const uintptr_t owner=SimulatedOwner(base,selector,byte,word);
    const uintptr_t attributes=owner?word(owner+0x1154):0,spec=word(copy.body+0x64);
    if(!attributes||word(copy.body)!=base+CharacterVt||word(copy.body+0x54)!=copy.pair[0]||
       word(copy.body+0x58)!=copy.pair[1]||!spec||!byte(spec+0x1C)||byte(spec+0x1F))return false;
    // movsx threshold (310E71) < movzx HP (310E6A), as for the local player.
    return int(word(copy.body+0x33C)&0xFFFF)>int(int16_t(word(attributes+0x2B0)&0xFFFF));
}

// 2D63D0 maps a requested grapple to a kill (kind 2: descriptors 6/7, whose
// victim action EADE68 kills on its first frame and is never replicated) in
// kill mode. The grapple that replaces `chosen`: the eligible kind-1 player
// descriptor of the kill's variant, else the first eligible one, with the
// same filters as retail's own choice and AndroidKey(requireEligible).
// NoGrapple when `chosen` is no player kill, is script-forced (+820), or no
// grapple qualifies (the kill then stands).
template<class Read8,class Read32>
unsigned GrappleForKill(uintptr_t base,uintptr_t selector,unsigned chosen,uint32_t directions,Read8 byte,Read32 word){
    if(!selector||word(selector)!=base+SelectorVt||word(selector+0x820)!=0xFFFFFFFFu)return NoGrapple;
    const uint32_t count=byte(selector+0x800),table=word(selector+0x818);
    if(!table||!count||count>25||chosen>=count)return NoGrapple;
    const uintptr_t kill=table+chosen*0x74;
    if(word(kill+8)!=2||!(word(kill+0xC)&1))return NoGrapple;
    unsigned first=NoGrapple;
    for(unsigned i=0;i<count;++i){
        const uintptr_t d=table+i*0x74;
        if(word(d+8)!=1||!(word(d+0xC)&1)||!(byte(selector+0x64+i*0x50)&2)||!(byte(d+0x12)&directions&0xF)||!word(d+0x14))continue;
        if(byte(d+0x10)==byte(kill+0x10))return i;
        if(first==NoGrapple)first=i;
    }
    return first;
}

// 26DA90 (hit victim EADF28, animation event) stamps the director's grapple
// clock (director+F8 = 0, +F4 = clock: 26DB64/26DB72), which 2F3CA0 reads
// for any player target, only for a local player victim. True when a melee
// hit on the copy outside its ownership window (copyLocal: its spec+1F during
// the call) by a locally simulated attacker skipped that stamp.
template<class Read8,class Read32>
bool GrappleClockStampDue(uintptr_t base,uintptr_t action,uintptr_t event,uintptr_t copy,bool copyLocal,Read8 byte,Read32 word){
    const uint32_t id=word(base+MeleeHitEvent);
    if(!action||!event||!copy||copyLocal||!id||word(event+8)!=id||
       word(action)!=base+HitVictimVt||word(action+4)!=copy)return false;
    const uintptr_t attacker=word(action+0x68),spec=attacker?word(attacker+0x64):0;
    return attacker&&word(attacker)==base+CharacterVt&&spec&&byte(spec+0x1F)&&word(word(base+0x12F0C88)+0x5C);
}
}

// Host hooks (npc_copy_kill.cpp): 310DE0 (kill-mode revert for the copy),
// 26DA90 (grapple clock stamp for the copy's melee hits).
void NpcCopyKillInstall();
// The 2D63D0 detour (clone_player_attack.cpp) after the original chose
// `choice`: a host Joe's kill of the copy becomes a replicated grapple.
uint32_t NpcCopyKillSelect(uintptr_t selector,uintptr_t victim,uintptr_t callerRva,uint32_t kind,uint32_t directions,uint32_t choice);
// npc-sync.json "paired.copyKill": counters and the last events.
std::string NpcCopyKillJson();
}
