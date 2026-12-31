#pragma once
#include <cstddef>
#include <cstdint>
#include <string>
// Per-player NPC attack pacing. Retail AI.exe dde66521..., RVAs.
//
// The AI director (world+5C) paces attacks on "the player" with one set of
// fields that only the LOCAL player (spec+1C && spec+1F) feeds and reads:
//   +D8  attack window open (byte)      2D4410 / 2D44A0 AND it into the token
//   +DC  last attacker                  diagnostics only (no pacing reader)
//   +E0  window closed at (game clock)  set when the victim action ends
//   +E4  breather (1.1 s), +E8 its cap  tuning, read by 335E50
//   +EC  reopen pending (byte)          335E50: D8 = 1 once now-E0 > F0+E4
//   +F0  extra breather min((n-1)*E4, E8), n = +10C (attackers on the player)
//   +F4  grapple clock, +F8 0 after a melee hit (2F3CA0 at 2F3E24/2F3E37:
//        grapple once now-F4 >= attr+2BC (5 s) while F8 == 0, else attr+2B8)
//   +10C candidate attackers of the local player (2E0080, local branch only)
// Writers, all for a local-player target: 26DA90 (hit victim EADF28,
// melee_hit event: DC, D8=0, EC=0, F8=0, F4=now), 25DDD0 (EADF28
// destructor: EC=1, D8=0, DC, E0=now), 26E3F0 (break EAE4B8 enter: D8=0,
// EC=0), 25F800 (EAE4B8 destructor: EC=1, D8=0, E0=now), 2F2AC0 (an
// attacker's attack finished, from its action destructors 25D180/25E180/
// 25A260/258FD0: for a grapple, kind 1, F4=now, F8=1, so the next grapple
// waits attr+2B8 = 10 s); 335E50 reopens D8 and reallocates the local
// player's token (2E0080 at 335F82) every frame, a non-local target's only
// every 0.5 s (3358D0, 2E0080 at 3359E5).
//
// The host keeps all of that for its own player. The client's copy gets a
// Shadow with the same layout at the same offsets: the victim-action hooks
// write it with retail's own values, the director update runs retail's reopen
// rule and the per-frame token on it, 2D4410/2D44A0 AND the shadow's window
// for an attacker of the copy, and 2F3CA0's grapple clock read (2F3E24) uses
// the shadow when its target is the copy. A copy victim action that runs
// inside the copy's ownership window (spec+1F set) took retail's local branch
// and wrote the real director: those writes are put back.
namespace aimp { namespace npc_attack_pacing {
constexpr uint32_t WindowOpen=0xD8,LastAttacker=0xDC,ClosedAt=0xE0,Breather=0xE4,BreatherCap=0xE8,Reopening=0xEC,
    ExtraBreather=0xF0,GrappleClock=0xF4,GrappleSinceHit=0xF8,Attackers=0x10C;
// Director entries (+18 array, +1C count, stride 6C): agent +4, target +30,
// engaged-with +3C, attack token +44 (2D4410), pursue token +4C (2D44A0).
constexpr uint32_t EntryArray=0x18,EntryCount=0x1C,EntryStride=0x6C,EntryAgent=4,EntryTarget=0x30,EntryEngaged=0x3C,
    EntryToken=0x44,EntryPursueToken=0x4C;
constexpr uint32_t CharacterVt=0xEF5D80,HitVictimVt=0xEADF28,GrappleVictimVt=0xEAE278,KillVictimVt=0xEADE68,BreakVt=0xEAE4B8;

// The director's pacing block, laid out as retail's (the 2F3E24 gate hands
// 2F3CA0 a pointer to it in place of the director).
struct Shadow {
    uint8_t before[WindowOpen];
    uint8_t windowOpen;uint8_t pad0[3];
    uint32_t lastAttacker;
    float closedAt,breather,breatherCap;
    uint8_t reopening;uint8_t pad1[3];
    float extraBreather,grappleClock;
    uint32_t grappleSinceHit;
    uint8_t pad2[Attackers-GrappleSinceHit-4];
    uint32_t attackers;
};
static_assert(offsetof(Shadow,windowOpen)==WindowOpen&&offsetof(Shadow,lastAttacker)==LastAttacker&&offsetof(Shadow,closedAt)==ClosedAt&&
              offsetof(Shadow,breather)==Breather&&offsetof(Shadow,breatherCap)==BreatherCap&&offsetof(Shadow,reopening)==Reopening&&
              offsetof(Shadow,extraBreather)==ExtraBreather&&offsetof(Shadow,grappleClock)==GrappleClock&&
              offsetof(Shadow,grappleSinceHit)==GrappleSinceHit&&offsetof(Shadow,attackers)==Attackers,"retail director layout");

// A player nobody attacked yet: window open, no hit on the clock (the
// checkpoint director: D8 1, F4 0, F8 6, 10C 0).
inline void Reset(Shadow& s){s.windowOpen=1;s.lastAttacker=0;s.closedAt=0;s.reopening=0;s.extraBreather=0;s.grappleClock=0;
    s.grappleSinceHit=1;s.attackers=0;}
// 26DA90 local branch (26DB38-26DB72): a melee hit lands.
inline void Hit(Shadow& s,float now,uint32_t attacker){s.lastAttacker=attacker;s.windowOpen=0;s.reopening=0;s.grappleSinceHit=0;s.grappleClock=now;}
// 25DDD0 (26DE8B-25DEAB): the hit-victim action ends; the breather starts.
inline void HitEnd(Shadow& s,float now,uint32_t attacker){s.reopening=1;s.windowOpen=0;s.lastAttacker=attacker;s.closedAt=now;}
// 26E3F0 (26E5F8/26E5FE): a grapple break starts.
inline void BreakBegin(Shadow& s){s.windowOpen=0;s.reopening=0;}
// 25F800 (25F89B-25F8BA): the break ends; the breather starts.
inline void BreakEnd(Shadow& s,float now){s.reopening=1;s.windowOpen=0;s.closedAt=now;}
// 2F2AC0 (2F2B8B-2F2BAA): a grapple (descriptor kind 1) on the player finished.
inline void AttackFinished(Shadow& s,float now,uint32_t kind){if(kind==1){s.grappleClock=now;s.grappleSinceHit=1;}}
// 335E50 (335EB5-335F3E) with the director's own tuning E4/E8, before the
// token pass: reopen once the breather elapsed, then the next breather's
// extra from the attackers the last token pass counted.
inline void Frame(Shadow& s,float now,float breather,float cap){
    s.breather=breather;s.breatherCap=cap;
    if(s.reopening&&now-s.closedAt>s.extraBreather+s.breather){s.windowOpen=1;s.reopening=0;}
    if(s.attackers>1){const float extra=float(s.attackers-1)*s.breather;s.extraBreather=extra>s.breatherCap?s.breatherCap:extra;}
    else s.extraBreather=0;
}

// 2D4410 (pursue=false, token +44) / 2D44A0 (pursue=true, token +4C) for an
// attacker of a local-player-class target with window `open`: retail's
// answer with `open` standing in for director+D8 (2D446E / 2D44FD).
template<class Read8,class Read32>
bool Allowed(uintptr_t director,uintptr_t attacker,uintptr_t target,bool pursue,bool open,Read8 byte,Read32 word){
    if(!target)return false;
    const uint32_t count=word(director+EntryCount);const uintptr_t entries=word(director+EntryArray);
    for(uint32_t i=0;i<count;++i){
        const uintptr_t e=entries+i*EntryStride;
        if(word(e+EntryAgent)!=attacker)continue;
        if(pursue){
            if(word(e+EntryEngaged)==target)return true;
            if(word(e+EntryTarget)!=target)continue;
            return byte(e+EntryPursueToken)&&open;
        }
        if(word(e+EntryTarget)!=target)continue;
        if(word(e+EntryEngaged)==target)return true;
        return byte(e+EntryToken)&&open;
    }
    return true;
}
// Director entries engaged with / holding the attack token for `target`.
template<class Read8,class Read32>
void Engagement(uintptr_t director,uintptr_t target,unsigned& engaged,unsigned& tokens,Read8 byte,Read32 word){
    engaged=tokens=0;if(!director||!target)return;
    const uint32_t count=word(director+EntryCount);const uintptr_t entries=word(director+EntryArray);
    for(uint32_t i=0;i<count&&i<64;++i){
        const uintptr_t e=entries+i*EntryStride;if(!word(e+EntryAgent))continue;
        if(word(e+EntryEngaged)==target)++engaged;
        if(word(e+EntryTarget)==target&&byte(e+EntryToken))++tokens;
    }
}

// What the victim is doing: one of retail's Android attack victim actions
// (hit EADF28, grapple EAE278, kill EADE68, break EAE4B8) or nothing.
enum Kind:uint8_t{None=0,HitKind=1,GrappleKind=2,KillKind=3,BreakKind=4};
template<class Read32>
Kind VictimKind(uintptr_t base,uintptr_t body,Read32 word){
    const uintptr_t action=body?word(body+0x36C):0;if(!action||word(action+4)!=body)return None;
    const uint32_t vt=word(action);
    return vt==base+HitVictimVt?HitKind:vt==base+GrappleVictimVt?GrappleKind:vt==base+KillVictimVt?KillKind:vt==base+BreakVt?BreakKind:None;
}

// Attack episodes of one victim (a run of hit/grapple/kill/break victim
// actions, sampled once per director update) and the gaps between them.
constexpr unsigned EpisodeRing=24;
struct Episode {float start=0,end=-1;uint8_t first=0,kinds=0,windowAtStart=0,engagedMax=0,tokensMax=0;};
struct Victim {
    uintptr_t body=0;
    Kind current=None;
    unsigned episodes=0,gaps=0,closedStarts=0,engagedMax=0,tokensMax=0;
    float lastEnd=-1,minGap=-1,maxGap=-1,sumGap=0;
    Episode ring[EpisodeRing];
};
inline void Rebind(Victim& v,uintptr_t body){if(v.body!=body){v=Victim{};v.body=body;}}
// One director update: `kind` now, the window this victim's pacing shows,
// and the director's engagement counts for it.
inline void Observe(Victim& v,float now,Kind kind,bool windowOpen,unsigned engaged,unsigned tokens){
    if(engaged>v.engagedMax)v.engagedMax=engaged;
    if(tokens>v.tokensMax)v.tokensMax=tokens;
    Episode* open=v.current!=None&&v.episodes?&v.ring[(v.episodes-1)%EpisodeRing]:nullptr;
    if(kind!=None&&v.current==None){
        Episode& e=v.ring[v.episodes%EpisodeRing];e=Episode{};e.start=now;e.first=kind;e.kinds=uint8_t(1u<<kind);
        e.windowAtStart=windowOpen?1:0;if(!windowOpen)++v.closedStarts;
        if(v.lastEnd>=0){const float gap=now-v.lastEnd;++v.gaps;v.sumGap+=gap;
            if(v.minGap<0||gap<v.minGap)v.minGap=gap;if(gap>v.maxGap)v.maxGap=gap;}
        ++v.episodes;open=&e;
    }
    else if(kind==None&&v.current!=None){if(open){open->end=now;open=nullptr;}v.lastEnd=now;}
    if(open&&kind!=None){open->kinds|=uint8_t(1u<<kind);
        if(engaged>open->engagedMax)open->engagedMax=uint8_t(engaged>255?255:engaged);
        if(tokens>open->tokensMax)open->tokensMax=uint8_t(tokens>255?255:tokens);}
    v.current=kind;
}
// The real director's pacing fields around a windowed copy victim action.
struct DirectorSnapshot {bool taken=false;uint8_t windowOpen=0,reopening=0;uint32_t lastAttacker=0,grappleSinceHit=0;float closedAt=0,grappleClock=0;};
}

// Host hooks (npc_attack_pacing.cpp): 335E50 (director update), 2D44A0
// (pursue permission), 2F3E24 (grapple clock read), 25DDD0 / 26E3F0 / 25F800
// (victim action director writes), 2F2AC0 (attack finished). 26DA90 and 2D4410 stay the existing
// detours (npc_copy_kill.cpp HitEvent, npc_paired_native.cpp DirectorAllows),
// which call in here.
void NpcAttackPacingInstall();
// Session tick (session.cpp, next to WorldActivityTick): this process is the
// admitted session's authority. Reset: any session reset.
void NpcAttackPacingTick(uint64_t authority,bool gameplay);
void NpcAttackPacingReset();
// [npc] attack_pacing_copy on, this process the host, a bound copy: the
// copy's shadow applies. Bookkeeping (episodes, the shadow itself) runs on the
// host either way so the retail baseline is measurable.
bool NpcAttackPacingApplies();
// 2D4410 for a copy target: -1 leaves the original's answer, else the answer.
int NpcAttackPacingAllowed(uintptr_t director,uintptr_t attacker,uintptr_t target);
// 26DA90 around the original, for a melee hit event on the copy's hit-victim
// action. Before: snapshot (returns whether the copy's window was open). After:
// the shadow write and, if the window ran retail's local branch, the restore.
// True when it handled the copy's hit (the caller skips the real stamp).
bool NpcAttackPacingCopyHit(uintptr_t action,uintptr_t event,const npc_attack_pacing::DirectorSnapshot& before,bool copyWindowed);
npc_attack_pacing::DirectorSnapshot NpcAttackPacingSnapshot();
// status.json combat.attackPacing / npc-sync.json.
std::string NpcAttackPacingJson();
}
