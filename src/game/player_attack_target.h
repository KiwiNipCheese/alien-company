#pragma once
#include <cstdint>
namespace aimp {
struct PlayerAttackTarget {
    uintptr_t body=0,player=0;
    uint32_t id=0,playerId=0,link=0,playerLink=0,pair[2]={};
};
// Only Android attackers were exercised with this player-role struggle adapter.
// Character vtables and paired descriptor layouts are shared across species;
// those checks alone do not authorize rewriting an Alien kill selection.
template<class Read> bool SupportedPlayerAttackAttacker(uintptr_t base,uintptr_t body,Read read) {
    uint32_t vt=0,profile=0,kind=0;
    return body && read(body,&vt) && vt==base+0xEF5D80 &&
        read(body+0x64,&profile) && profile && read(uintptr_t(profile)+4,&kind) && kind==2;
}
template<class Read> bool ValidPlayerAttackTarget(uintptr_t base,const PlayerAttackTarget& t,Read read) {
    bool ok=true;
    auto word=[&](uintptr_t p){uint32_t n=0;if(!read(p,&n))ok=false;return n;};
    const uint32_t vt=static_cast<uint32_t>(base+0xEF5D80);
    if(!t.body || !t.player || t.body==t.player || !t.id || !t.playerId || t.id==t.playerId ||
       !t.link || !t.playerLink || t.link==t.playerLink || !t.pair[0] || !t.pair[1])return false;
    if(word(t.body)!=vt || word(t.player)!=vt || word(t.body+0x50)!=t.id || word(t.player+0x50)!=t.playerId ||
       word(t.body+0x7C8)!=t.link || word(t.player+0x7C8)!=t.playerLink ||
       word(t.body+0x54)!=t.pair[0] || word(t.body+0x58)!=t.pair[1] ||
       !(word(t.body+0x33C)&0xffff) || !(word(t.player+0x33C)&0xffff) ||
       word(base+0x1307A48)!=t.player)return false;
    unsigned slots=0;
    for(unsigned i=1;i<18;i++)if(word(base+0x1307A48+i*0xB0)==t.body)++slots;
    if(slots!=1)return false;
    const uintptr_t recognition=word(t.player+0x31C),profile=word(t.body+0x64);
    if(!recognition || !(word(recognition+0x48)&0xff) || !profile)return false;
    const auto kind=word(profile+4);
    return kind!=2 && kind!=7 && ok;
}
// The fully audited selector uses the victim only for classification, regardless
// of its caller. Restrict to retail code, not two guessed attack-entry callers.
inline bool PlayerAttackCaller(uintptr_t rva){return rva>=0x1000 && rva<0xD9F000;}
// Native descriptor table is 25 entries maximum, stride74. These are eligibility
// checks, not animation-name guesses; kind2 contains BOTH player and NPC grabs.
inline bool PlayerAttackChoice(uint32_t index,uint32_t count,uint32_t mask,uint32_t flags) {
    return count && count<=25 && index<count && (mask&1) && (flags&2);
}
inline bool PlayerStruggleChoice(uint32_t kind,uint32_t mask,uint32_t flags,uint32_t directions,uint32_t requested,uint32_t weight) {
    return kind==1 && (mask&1) && (flags&2) && (directions&requested&0xff) && weight>0;
}
// Victim setup275560 kills non-player victims at2756B4. Skip only this
// initialization block for an independently owned, living clone in kind1.
// The actual native damage/tick and breakout paths remain untouched.
template<class Read> bool ValidCloneVictimSetup(uintptr_t base,const PlayerAttackTarget& t,uintptr_t action,Read read) {
    if(!action || !ValidPlayerAttackTarget(base,t,read))return false;
    bool ok=true;
    auto word=[&](uintptr_t p){uint32_t n=0;if(!read(p,&n))ok=false;return n;};
    if(word(action)!=base+0xEAE278 || word(action+4)!=t.body)return false;
    const uintptr_t attacker=word(action+0xD0),paired=word(action+0xB8),descriptor=word(action+0xBC);
    if(!attacker || attacker==t.body || attacker==t.player || !paired || !descriptor ||
       !SupportedPlayerAttackAttacker(base,attacker,read))return false;
    if(word(attacker)!=base+0xEF5D80 || !word(attacker+0x50) ||
       word(action+0xD4)!=word(attacker+0x50) || !(word(attacker+0x33C)&0xffff) ||
       word(paired)!=base+0xEAE1B8 || word(paired+4)!=attacker ||
       word(paired+0x44)!=t.body || word(paired+0x48)!=t.id ||
       word(paired+0xD8)!=t.pair[0] || word(paired+0xDC)!=t.pair[1] ||
       word(paired+0x4C)!=descriptor || word(descriptor+8)!=1 || !(word(descriptor+0xC)&1))return false;
    const uintptr_t selector=word(attacker+0x34B4);
    if(!selector || word(selector)!=base+0xECC390)return false;
    const uintptr_t table=word(selector+0x818);
    const auto count=word(selector+0x800)&0xff,index=word(paired+0xE0)&0xff;
    return table && count && count<=25 && index<count && descriptor==table+index*0x74 && ok;
}
// Short-lived proof captured immediately before the final native mash input.
// Never infer breakout permission just from an actor being the armed clone.
struct CloneBreakoutProof {
    uintptr_t victimAction=0,attacker=0;
    uint32_t attackerId=0,attackerPair[2]={},variant=0;
};
template<class Read> bool ValidBreakoutPair(uintptr_t base,const PlayerAttackTarget& t,const CloneBreakoutProof& p,Read read) {
    if(!ValidPlayerAttackTarget(base,t,read) || !SupportedPlayerAttackAttacker(base,p.attacker,read) || !p.victimAction || !p.attacker ||
       p.attacker==t.body || p.attacker==t.player || !p.attackerId || !p.attackerPair[0] || !p.attackerPair[1])return false;
    bool ok=true;
    auto word=[&](uintptr_t at){uint32_t n=0;if(!read(at,&n))ok=false;return n;};
    return word(p.attacker)==base+0xEF5D80 && word(p.attacker+0x50)==p.attackerId &&
        word(p.attacker+0x54)==p.attackerPair[0] && word(p.attacker+0x58)==p.attackerPair[1] &&
        (word(p.attacker+0x33C)&0xffff) && ok;
}
template<class Read> bool ValidBreakoutMessage(uintptr_t base,const PlayerAttackTarget& t,const CloneBreakoutProof& p,
                                            uintptr_t body,uintptr_t message,Read read) {
    if(body!=t.body || !message || !ValidBreakoutPair(base,t,p,read))return false;
    bool ok=true;
    auto word=[&](uintptr_t at){uint32_t n=0;if(!read(at,&n))ok=false;return n;};
    return word(body+0x36C)==p.victimAction && word(p.victimAction)==base+0xEAE278 &&
        word(p.victimAction+4)==body && word(p.victimAction+0xD0)==p.attacker &&
        word(p.victimAction+0xD4)==p.attackerId && word(message)==p.attacker &&
        !(word(message+4)&0xffff) && word(message+8)==p.variant && ok;
}
template<class Read> bool ValidBreakoutCameraSetup(uintptr_t base,const PlayerAttackTarget& t,const CloneBreakoutProof& p,
                                                uintptr_t action,Read read) {
    if(!action || !ValidBreakoutPair(base,t,p,read))return false;
    bool ok=true;
    auto word=[&](uintptr_t at){uint32_t n=0;if(!read(at,&n))ok=false;return n;};
    const uintptr_t body=word(action+4);
    const bool victim=body==t.body;
    if(!victim && body!=p.attacker)return false;
    // 78=paired role, 79=failed break, 80=trap. Only successful ordinary grapple.
    return word(action)==base+0xEAE4B8 && word(body+0x36C)==action &&
        (word(action+0x78)&0xffff)==(victim?1u:0u) && !(word(action+0x80)&0xff) &&
        word(action+0x7C)==p.variant && word(action+0x6C)==(victim?p.attackerPair[0]:t.pair[0]) &&
        word(action+0x70)==(victim?p.attackerPair[1]:t.pair[1]) && ok;
}
}
