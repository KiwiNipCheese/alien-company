#pragma once
#include "net/hiding_wire.h"
#include "game/player_hiding_kill_state.h"
namespace aimp::hiding_kill_wire {
using hiding_wire::Put;using hiding_wire::Get;
constexpr uint32_t Magic=0x314c4b48;constexpr unsigned Header=80,MaxBytes=Header+hiding_wire::MaxBytes;
enum class Kind:uint8_t {Event=1,Applied=2,Abort=3};
struct Packet {Kind kind=Kind::Event;hiding_wire::LoadKey load;hiding_wire::Epoch source,target;hiding_kill::Event event;uint16_t age=0;};
inline bool Same(const Packet& a,const Packet& b){return a.load==b.load&&a.source==b.source&&a.target==b.target&&hiding_kill::Same(a.event,b.event);}
inline bool Valid(const Packet& p){return unsigned(p.kind)>=1&&unsigned(p.kind)<=3&&p.load.Valid()&&p.source.Valid()&&p.target.Valid()&&hiding_kill::Valid(p.event);}
inline unsigned Encode(const Packet& p,uint8_t* b,unsigned capacity){if(!b||capacity<Header||!Valid(p))return 0;
    hiding_wire::Packet nested;nested.load=p.load;nested.source=p.source;nested.target=p.target;nested.state=p.event.hiding;
    const auto size=hiding_wire::Encode(nested,b+Header,capacity-Header);if(!size)return 0;
    std::memset(b,0,Header);Put(b,Magic,4);b[4]=1;b[5]=uint8_t(p.kind);const auto& e=p.event;
    Put(b+8,e.revision,8);Put(b+16,e.sequence,4);Put(b+20,e.sourceMs,4);Put(b+24,e.hidingRevision,4);Put(b+28,e.alienIncarnation,4);
    Put(b+36,p.age,2);b[38]=e.variant;b[39]=uint8_t(e.victim);b[40]=uint8_t(e.phase);b[41]=uint8_t(e.end);b[42]=uint8_t(e.alienPath.count);Put(b+44,size,2);
    for(unsigned i=0;i<e.alienPath.count;++i)Put(b+48+4*i,e.alienPath.ids[i],4);return Header+size;
}
inline bool Decode(const uint8_t* b,unsigned n,Packet& out){out={};if(!b||n<Header+hiding_wire::Header||n>MaxBytes||Get(b,4)!=Magic||b[4]!=1||
    Get(b+6,2)||Get(b+32,4)||b[43]||Get(b+46,2)||n!=Header+Get(b+44,2)||
    // The attacker, Alien or Joe, is any streamed NPC path of up to 8 ids (every authored Alien has 6 or 7).
    !b[42]||b[42]>hiding_kill::MaxAttackerPath)return false;
    for(unsigned i=b[42];i<8;++i)if(Get(b+48+4*i,4))return false;
    hiding_wire::Packet nested;if(!hiding_wire::Decode(b+Header,n-Header,nested)||nested.kind!=hiding_wire::Kind::State||nested.age||nested.observedMs)return false;
    Packet p;p.kind=Kind(b[5]);p.load=nested.load;p.source=nested.source;p.target=nested.target;p.event.hiding=nested.state;p.age=uint16_t(Get(b+36,2));auto& e=p.event;
    e.revision=Get(b+8,8);e.sequence=uint32_t(Get(b+16,4));e.sourceMs=uint32_t(Get(b+20,4));e.hidingRevision=uint32_t(Get(b+24,4));e.alienIncarnation=uint32_t(Get(b+28,4));
    e.variant=b[38];e.victim=npc_paired::Victim(b[39]);e.phase=hiding_kill::Phase(b[40]);e.end=hiding_kill::End(b[41]);e.alienPath.count=b[42];
    for(unsigned i=0;i<e.alienPath.count;++i)e.alienPath.ids[i]=uint32_t(Get(b+48+4*i,4));if(!Valid(p))return false;out=p;return true;
}
// Immutable, ordered action receipts. A new action cannot replace a native
// owner until the previous action's actual terminal callback was received.
inline bool Follows(const hiding_kill::Event& previous,const hiding_kill::Event& next){
    if(!hiding_kill::Valid(next))return false;if(!previous.revision)return next.phase==hiding_kill::Phase::Begin&&next.sequence==1;
    if(!hiding_kill::Valid(previous))return false;
    if(next.revision==previous.revision)return hiding_kill::SameAction(previous,next)&&next.sequence==previous.sequence+1&&
        int32_t(next.sourceMs-previous.sourceMs)>=0&&previous.phase!=hiding_kill::Phase::Ended&&
        (next.phase==hiding_kill::Phase::Ended||(previous.phase==hiding_kill::Phase::Begin&&next.phase==hiding_kill::Phase::Active));
    return next.revision>previous.revision&&next.sequence==1&&next.phase==hiding_kill::Phase::Begin&&previous.phase==hiding_kill::Phase::Ended&&int32_t(next.sourceMs-previous.sourceMs)>=0;
}
}
