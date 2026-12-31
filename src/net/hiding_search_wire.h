#pragma once
#include "net/hiding_wire.h"
#include "game/entity_path.h"
// HKS1: the locker-search QTE relay.
// A local hider gets the breath-hold prompt when an NPC searches its cupboard:
// the occupied spot's SearchFlareHidingSpotCombi_1 fires Alien_started ->
// StartedLockerSearch (1CB57EB8) -> if_player_is_hiding -> CanStartQTE ->
// QTE_Started (LT within 1-2 s, then the left stick held back until
// EndOfSearchJob's 2 s -> SafeToStartBreathing; FailQTE -> ClosestNPC_Attacks).
// The hidden client's searcher is the host's Alien, so the host tells the
// client "your cupboard is being searched" (Search), the client runs that same
// authored chain on its own player and pad, and reports what its own graph
// decided (Verdict). The host stays authoritative: a Failed verdict fires the
// copy's private ClosestNPC_Attacks with the searching Alien, the existing
// hiding kill (HKL1) does the rest; a missing verdict is a survived search.
// Search state is idempotent and resent until resolved (State, not events).
namespace aimp::hiding_search_wire {
using hiding_wire::Put;using hiding_wire::Get;using hiding_wire::LoadKey;using hiding_wire::Epoch;
constexpr uint32_t Magic=0x31534B48;constexpr unsigned Header=84,MaxPath=16,MaxBytes=Header+4*MaxPath;
enum class Kind:uint8_t {Search=1,Verdict=2};
// Search (host -> client): Searching while the Alien searches, Ended after.
// Verdict (client -> host): Started (the prompt began), Won, Failed, Refused
// (the client is not hidden in that cupboard, no prompt).
enum class Phase:uint8_t {Searching=1,Ended=2};
enum class Verdict:uint8_t {None=0,Started=1,Won=2,Failed=3,Refused=4};
struct Packet {
    Kind kind=Kind::Search;LoadKey load;Epoch source,target;
    uint32_t serial=0,hidingRevision=0,sourceMs=0,alienIncarnation=0,resolved=0;
    uint8_t phase=0;  // Phase for Search, Verdict for Verdict
    entity_path::Path alienPath;  // Search only
};
inline bool Final(Verdict v){return v==Verdict::Won||v==Verdict::Failed||v==Verdict::Refused;}
inline bool Valid(const Packet& p){
    if(!p.load.Valid()||!p.source.Valid()||!p.target.Valid()||!p.serial||p.resolved>p.serial)return false;
    if(p.alienPath.count>MaxPath)return false;
    for(unsigned i=p.alienPath.count;i<entity_path::Path::Capacity;++i)if(p.alienPath.ids[i])return false;
    if(p.kind==Kind::Search)return (p.phase==uint8_t(Phase::Searching)||p.phase==uint8_t(Phase::Ended))&&p.hidingRevision&&
        p.alienIncarnation&&p.alienPath.count>0;
    if(p.kind==Kind::Verdict)return p.phase>=uint8_t(Verdict::Started)&&p.phase<=uint8_t(Verdict::Refused)&&!p.alienPath.count&&!p.alienIncarnation&&!p.resolved;
    return false;
}
inline unsigned Encode(const Packet& p,uint8_t* b,unsigned capacity){const unsigned n=Header+4*p.alienPath.count;
    if(!b||capacity<n||!Valid(p))return 0;std::memset(b,0,n);Put(b,Magic,4);b[4]=1;b[5]=uint8_t(p.kind);b[6]=p.phase;b[7]=uint8_t(p.alienPath.count);
    Put(b+8,p.load.host,8);Put(b+16,p.load.hostNonce,8);Put(b+24,p.load.clientNonce,8);Put(b+32,p.load.sequence,4);
    Put(b+36,p.source.session,8);Put(b+44,p.source.generation,4);Put(b+48,p.target.session,8);Put(b+56,p.target.generation,4);
    Put(b+60,p.serial,4);Put(b+64,p.hidingRevision,4);Put(b+68,p.sourceMs,4);Put(b+72,p.alienIncarnation,4);Put(b+76,p.resolved,4);
    for(unsigned i=0;i<p.alienPath.count;++i)Put(b+Header+4*i,p.alienPath.ids[i],4);return n;
}
inline bool Decode(const uint8_t* b,unsigned n,Packet& out){out={};
    if(!b||n<Header||Get(b,4)!=Magic||b[4]!=1||b[7]>MaxPath||n!=Header+4u*b[7]||Get(b+80,4))return false;
    Packet p;p.kind=Kind(b[5]);p.phase=b[6];p.alienPath.count=b[7];
    p.load={Get(b+8,8),Get(b+16,8),Get(b+24,8),uint32_t(Get(b+32,4))};p.source={Get(b+36,8),uint32_t(Get(b+44,4))};p.target={Get(b+48,8),uint32_t(Get(b+56,4))};
    p.serial=uint32_t(Get(b+60,4));p.hidingRevision=uint32_t(Get(b+64,4));p.sourceMs=uint32_t(Get(b+68,4));p.alienIncarnation=uint32_t(Get(b+72,4));p.resolved=uint32_t(Get(b+76,4));
    for(unsigned i=0;i<p.alienPath.count;++i)p.alienPath.ids[i]=uint32_t(Get(b+Header+4*i,4));
    if(!Valid(p))return false;out=p;return true;
}
}
