#pragma once
#include "game/access_catalog.h"
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
namespace aimp::access_wire {
// Host-owned door access. Two fixed-layout messages:
//   ACS1 host -> client: every resolved switch value, the party's keycards and
//        gating tools (the union the host applied), the outcome of the newest
//        client request. A state, not an event: resent every 250 ms, idempotent.
//   ACC1 client -> host: the client's own keycards/tools (so the host can take
//        the union) and at most one switch request from its own interaction.
// Both carry the load barrier's key; anything from another load is dropped.
constexpr uint32_t StateMagic=0x31534341,ClientMagic=0x31434341;
constexpr unsigned Bits=access_catalog::Count,BitmapBytes=(Bits+7)/8,MaxKeycards=30,Tools=8;
struct LoadKey {uint64_t hostNonce=0,clientNonce=0;uint32_t sequence=0;
    bool Valid()const{return hostNonce&&clientNonce&&sequence;}
    bool operator==(const LoadKey& o)const{return hostNonce==o.hostNonce&&clientNonce==o.clientNonce&&sequence==o.sequence;}};
struct Party {
    uint8_t keycards=0;std::array<uint32_t,MaxKeycards> uids{};
    uint8_t toolsHas=0;std::array<uint32_t,Tools> levels{};
    bool HasKeycard(uint32_t uid)const{for(unsigned i=0;i<keycards;++i)if(uids[i]==uid)return true;return false;}
    bool AddKeycard(uint32_t uid){if(!uid||HasKeycard(uid)||keycards>=MaxKeycards)return false;uids[keycards++]=uid;
        std::sort(uids.begin(),uids.begin()+keycards);return true;}
    bool operator==(const Party& o)const{if(keycards!=o.keycards||toolsHas!=o.toolsHas||levels!=o.levels)return false;
        for(unsigned i=0;i<keycards;++i)if(uids[i]!=o.uids[i])return false;return true;}
};
// Party progression only ever grows: keycards are a set, a tool is had once and
// its level never drops. The union can therefore never revoke anything.
inline bool Merge(Party& into,const Party& other){
    bool changed=false;for(unsigned i=0;i<other.keycards&&i<MaxKeycards;++i)changed|=into.AddKeycard(other.uids[i]);
    if((into.toolsHas|other.toolsHas)!=into.toolsHas){into.toolsHas|=other.toolsHas;changed=true;}
    for(unsigned t=0;t<Tools;++t)if(other.levels[t]>into.levels[t]){into.levels[t]=other.levels[t];changed=true;}
    return changed;
}
// What `target` lacks of `wanted` (the native grants to run on that machine).
inline Party Missing(const Party& target,const Party& wanted){
    Party out;for(unsigned i=0;i<wanted.keycards;++i)if(!target.HasKeycard(wanted.uids[i]))out.AddKeycard(wanted.uids[i]);
    out.toolsHas=uint8_t(wanted.toolsHas&~target.toolsHas);
    for(unsigned t=0;t<Tools;++t)if(wanted.levels[t]>target.levels[t])out.levels[t]=wanted.levels[t];
    return out;
}
inline bool Empty(const Party& p){if(p.keycards||p.toolsHas)return false;for(auto l:p.levels)if(l)return false;return true;}
// Progression equipment, shared by both players (ammo, parts, medkits and throwables stay each player's own):
// the seven native equipment slots (shotgun, revolver, melee, cattleprod, flamethrower, boltgun, motion tracker) and the
// seven blueprints with their level (0 = not known). Key items (detonator, radioscanner, motiontracker, ...) are no
// inventory state: 39BB20 says yes to an item with the vanish flag and keeps nothing; the level's script is their state.
constexpr unsigned GearSlots=7,GearRecipes=7,GearRecipeLevels=3;
struct Gear {
    uint8_t weapons=0;std::array<uint8_t,GearRecipes> recipes{};
    bool operator==(const Gear& o)const{return weapons==o.weapons&&recipes==o.recipes;}
    bool Empty()const{return *this==Gear{};}
    bool Valid()const{if(weapons>>GearSlots)return false;for(auto r:recipes)if(r>GearRecipeLevels)return false;return true;}
};
// Unlike keycards, the story takes equipment away again (a confiscated gun), so "whatever either has"
// would hand it straight back. What is shared is the moment of gaining: the party's gear follows what a player gains and
// loses, and a player who keeps something the other lost is not a new gain. Blueprints are never lost.
struct GearParty {
    Gear gear;Gear seen[2]{};bool known[2]{};
    bool Observe(unsigned side,const Gear& now){
        if(side>1||!now.Valid())return false;
        const Gear before=known[side]?seen[side]:Gear{},was=gear;
        gear.weapons=uint8_t((gear.weapons&~(before.weapons&~now.weapons))|(now.weapons&~before.weapons));
        for(unsigned i=0;i<GearRecipes;++i)gear.recipes[i]=std::max(gear.recipes[i],now.recipes[i]);
        seen[side]=now;known[side]=true;return !(gear==was);
    }
};
// On each machine: what to grant its own player. Something it has just lost is not granted back before the party's gear
// says so too (the host's answer is a round trip behind the loss).
struct GearGrants {
    Gear before;uint8_t lost=0;bool known=false;
    Gear Missing(const Gear& now,const Gear& party){
        if(known)lost|=uint8_t(before.weapons&~now.weapons);
        before=now;known=true;
        lost&=uint8_t(party.weapons&~now.weapons);
        Gear out;out.weapons=uint8_t(party.weapons&~now.weapons&~lost);
        for(unsigned i=0;i<GearRecipes;++i)if(party.recipes[i]>now.recipes[i])out.recipes[i]=party.recipes[i];
        return out;
    }
};
using Bitmap=std::array<uint8_t,BitmapBytes>;
inline bool Bit(const Bitmap& b,unsigned i){return i<Bits&&(b[i/8]>>(i%8)&1);}
inline void SetBit(Bitmap& b,unsigned i,bool v){if(i>=Bits)return;if(v)b[i/8]|=uint8_t(1u<<(i%8));else b[i/8]&=uint8_t(~(1u<<(i%8)));}
enum class Outcome:uint8_t {None=0,Applied=1,AlreadyThere=2,NotRequestable=3,OutOfReach=4,Unresolved=5,Busy=6};
inline const char* OutcomeName(Outcome o){
    switch(o){case Outcome::Applied:return "applied";case Outcome::AlreadyThere:return "already_there";case Outcome::NotRequestable:return "not_requestable";
    case Outcome::OutOfReach:return "out_of_reach";case Outcome::Unresolved:return "unresolved";case Outcome::Busy:return "busy";default:return "none";}
}
struct State {
    LoadKey load;uint32_t sequence=0;Bitmap known{},values{};Party party;Gear gear;
    uint32_t requestId=0;Outcome outcome=Outcome::None;
};
struct Client {
    LoadKey load;uint32_t sequence=0;Party party;Gear gear;
    uint32_t requestId=0;uint16_t index=0;uint8_t value=0;uint16_t ageMs=0;
};
namespace detail {
inline void Put(uint8_t* p,uint64_t v,unsigned n){for(unsigned i=0;i<n;++i)p[i]=uint8_t(v>>(8*i));}
inline uint64_t Get(const uint8_t* p,unsigned n){uint64_t v=0;for(unsigned i=0;i<n;++i)v|=uint64_t(p[i])<<(8*i);return v;}
constexpr unsigned PartyBytes=1+4*MaxKeycards+1+4*Tools,GearBytes=1+GearRecipes;
inline uint8_t* PutGear(uint8_t* p,const Gear& g){*p++=g.weapons;for(auto r:g.recipes)*p++=r;return p;}
inline const uint8_t* GetGear(const uint8_t* p,Gear& g,bool& ok){g.weapons=*p++;for(auto& r:g.recipes)r=*p++;if(!g.Valid())ok=false;return p;}
inline uint8_t* PutParty(uint8_t* p,const Party& party){*p++=party.keycards;for(unsigned i=0;i<MaxKeycards;++i,p+=4)Put(p,i<party.keycards?party.uids[i]:0,4);
    *p++=party.toolsHas;for(unsigned t=0;t<Tools;++t,p+=4)Put(p,party.levels[t],4);return p;}
inline const uint8_t* GetParty(const uint8_t* p,Party& party,bool& ok){party={};const unsigned n=*p++;if(n>MaxKeycards){ok=false;return p;}
    Party raw;for(unsigned i=0;i<MaxKeycards;++i,p+=4){const auto uid=uint32_t(Get(p,4));if(i<n){if(!uid){ok=false;}else raw.AddKeycard(uid);}else if(uid)ok=false;}
    party.keycards=raw.keycards;party.uids=raw.uids;party.toolsHas=*p++;for(unsigned t=0;t<Tools;++t,p+=4)party.levels[t]=uint32_t(Get(p,4));return p;}
inline uint8_t* PutLoad(uint8_t* p,const LoadKey& k){Put(p,k.hostNonce,8);Put(p+8,k.clientNonce,8);Put(p+16,k.sequence,4);return p+20;}
inline const uint8_t* GetLoad(const uint8_t* p,LoadKey& k){k.hostNonce=Get(p,8);k.clientNonce=Get(p+8,8);k.sequence=uint32_t(Get(p+16,4));return p+20;}
}
constexpr unsigned StateBytes=8+20+4+2*BitmapBytes+detail::PartyBytes+detail::GearBytes+4+1;
constexpr unsigned ClientBytes=8+20+4+detail::PartyBytes+detail::GearBytes+4+2+1+2;
inline unsigned Encode(const State& s,uint8_t* out,unsigned capacity){
    using namespace detail;if(!out||capacity<StateBytes||!s.load.Valid()||!s.gear.Valid())return 0;std::memset(out,0,StateBytes);
    Put(out,StateMagic,4);out[4]=2;auto p=PutLoad(out+8,s.load);Put(p,s.sequence,4);p+=4;
    std::memcpy(p,s.known.data(),BitmapBytes);p+=BitmapBytes;std::memcpy(p,s.values.data(),BitmapBytes);p+=BitmapBytes;
    p=PutGear(PutParty(p,s.party),s.gear);Put(p,s.requestId,4);p[4]=uint8_t(s.outcome);return StateBytes;
}
inline bool Decode(const uint8_t* in,unsigned size,State& out){
    using namespace detail;out={};if(!in||size!=StateBytes||Get(in,4)!=StateMagic||in[4]!=2)return false;
    State s;auto p=GetLoad(in+8,s.load);s.sequence=uint32_t(Get(p,4));p+=4;
    std::memcpy(s.known.data(),p,BitmapBytes);p+=BitmapBytes;std::memcpy(s.values.data(),p,BitmapBytes);p+=BitmapBytes;
    bool ok=true;p=GetParty(p,s.party,ok);p=GetGear(p,s.gear,ok);s.requestId=uint32_t(Get(p,4));s.outcome=Outcome(p[4]);
    for(unsigned i=0;i<BitmapBytes;++i)if(s.values[i]&~s.known[i])ok=false;          // a value only where known
    if(!ok||!s.load.Valid()||uint8_t(s.outcome)>uint8_t(Outcome::Busy))return false;out=s;return true;
}
inline unsigned Encode(const Client& c,uint8_t* out,unsigned capacity){
    using namespace detail;if(!out||capacity<ClientBytes||!c.load.Valid()||!c.gear.Valid()||(c.requestId&&c.index>=Bits)||c.value>1)return 0;
    std::memset(out,0,ClientBytes);Put(out,ClientMagic,4);out[4]=2;auto p=PutLoad(out+8,c.load);Put(p,c.sequence,4);p+=4;
    p=PutGear(PutParty(p,c.party),c.gear);Put(p,c.requestId,4);Put(p+4,c.index,2);p[6]=c.value;Put(p+7,c.ageMs,2);return ClientBytes;
}
inline bool Decode(const uint8_t* in,unsigned size,Client& out){
    using namespace detail;out={};if(!in||size!=ClientBytes||Get(in,4)!=ClientMagic||in[4]!=2)return false;
    Client c;auto p=GetLoad(in+8,c.load);c.sequence=uint32_t(Get(p,4));p+=4;bool ok=true;p=GetParty(p,c.party,ok);p=GetGear(p,c.gear,ok);
    c.requestId=uint32_t(Get(p,4));c.index=uint16_t(Get(p+4,2));c.value=p[6];c.ageMs=uint16_t(Get(p+7,2));
    if(!ok||!c.load.Valid()||c.value>1||(c.requestId&&c.index>=Bits))return false;out=c;return true;
}
// A value the client's own script writes although the host's newest state already has it is no use of a player: it is the script's echo of the
// host's change that was just applied here (the package unlocks its two mechanisms). Asked of the host it came back as "already there", or, when
// the host's story had locked the door again meanwhile, it unlocked it once more (door 15, TECH_HUB).
inline bool Echo(bool following,const Bitmap& hostKnown,const Bitmap& hostValues,unsigned index,bool value){
    return following&&Bit(hostKnown,index)&&Bit(hostValues,index)==value;}
// The host's decision on one client switch request (the native side supplies
// the current value and the copy's distance to the door; <0 = unknown).
inline Outcome Decide(unsigned index,bool requested,bool resolved,bool current,float copyDistance){
    if(!access_catalog::RequestableWrite(index,requested))return Outcome::NotRequestable;
    if(!resolved)return Outcome::Unresolved;
    if(current==requested)return Outcome::AlreadyThere;
    if(access_catalog::Mechanism(index)&&(copyDistance<0||copyDistance>access_catalog::MechanismReachM))return Outcome::OutOfReach;
    return Outcome::Applied;
}
}
