#pragma once
#include "game/player_hiding_state.h"
#include "net/pickup_wire.h"
namespace aimp::hiding_wire {
using LoadKey=pickup_wire::LoadKey;using Epoch=pickup_wire::Epoch;
using pickup_wire::Put;using pickup_wire::Get;
// MaxPath: the longest place of the session levels has 11 ids (TECH_RND). Until 0.10.12 it was OldMaxPath: 60 of the 356 places (BSP_TORRENS 4,
// TECH_RND 38, TECH_RND_HZDLAB 18) could not be written at all, and the friend stood in the open. An older game
// would refuse a longer packet, but never gets one: two builds do not pass the load barrier (load_wire.h, identity.module).
constexpr uint32_t Magic=0x31444948;constexpr unsigned Header=148,OldMaxPath=8,MaxPath=16,MaxBytes=Header+4*MaxPath;
// Hello: envelope only (state, observedMs and age all zero). A prepared
//   endpoint repeats it until it is ready; the peer captures its baseline
//   (revision 1) only after this Hello proved the endpoint can admit it, so
//   the baseline is fresh whatever the admission skew.
// Refused: the receiver could not admit this exact baseline (revision 1,
//   Outside) within the ordered-event window (a stall on either side). The
//   sender, which has nothing newer, captures a fresh revision 1 instead.
enum class Kind:uint8_t {State=1,Applied=2,Heartbeat=3,Abort=4,Hello=5,Refused=6};
struct Packet {Kind kind=Kind::State;LoadKey load;Epoch source,target;PlayerHidingState state;
    uint32_t observedMs=0;uint16_t age=0;};
inline bool Same(const Packet& a,const Packet& b){return a.load==b.load&&a.source==b.source&&a.target==b.target&&PlayerHidingStateSame(a.state,b.state);}
inline bool EmptyState(const PlayerHidingState& s){
    if(s.revision||s.sourceMs||s.afterTransitionRevision||s.phase!=PlayerHidingPhase::Outside||s.alienVariant||s.flags||
       s.invisible||s.nearestValid||s.seen||s.motionTracker||s.path.count)return false;
    for(auto id:s.path.ids)if(id)return false;
    for(float v:s.matrix)if(v!=0.f)return false;
    for(float v:s.nearest)if(v!=0.f)return false;
    return true;
}
inline bool Valid(const Packet& p){
    if(unsigned(p.kind)<1||unsigned(p.kind)>6||!p.load.Valid()||!p.source.Valid()||!p.target.Valid())return false;
    if(p.kind==Kind::Hello)return EmptyState(p.state)&&!p.observedMs&&!p.age;
    if(p.kind==Kind::Refused&&(p.state.revision!=1||p.state.phase!=PlayerHidingPhase::Outside))return false;
    return p.state.path.count<=MaxPath&&PlayerHidingStateValid(p.state);}
inline unsigned Encode(const Packet& p,uint8_t* b,unsigned capacity){const unsigned n=Header+4*p.state.path.count;
    if(!b||capacity<n||!Valid(p))return 0;std::memset(b,0,n);Put(b,Magic,4);b[4]=1;b[5]=uint8_t(p.kind);
    Put(b+8,p.load.host,8);Put(b+16,p.load.hostNonce,8);Put(b+24,p.load.clientNonce,8);Put(b+32,p.load.sequence,4);
    Put(b+36,p.source.session,8);Put(b+44,p.source.generation,4);Put(b+48,p.target.session,8);Put(b+56,p.target.generation,4);
    Put(b+60,p.state.revision,4);Put(b+64,p.state.sourceMs,4);Put(b+68,p.state.afterTransitionRevision,4);Put(b+72,p.observedMs,4);Put(b+76,p.age,2);
    b[78]=uint8_t(p.state.phase);b[79]=uint8_t(p.state.invisible)|(uint8_t(p.state.nearestValid)<<1)|(uint8_t(p.state.seen)<<2)|(uint8_t(p.state.motionTracker)<<3);Put(b+80,p.state.flags,4);b[84]=uint8_t(p.state.path.count);b[85]=p.state.alienVariant;
    for(unsigned i=0;i<12;++i){uint32_t f;std::memcpy(&f,p.state.matrix+i,4);Put(b+88+4*i,f,4);}
    for(unsigned i=0;i<3;++i){uint32_t f;std::memcpy(&f,p.state.nearest+i,4);Put(b+136+4*i,f,4);}
    for(unsigned i=0;i<p.state.path.count;++i)Put(b+Header+4*i,p.state.path.ids[i],4);return n;
}
inline bool Decode(const uint8_t* b,unsigned n,Packet& out){out={};if(!b||n<Header||Get(b,4)!=Magic||b[4]!=1||Get(b+6,2)||
    (b[79]&~15)||Get(b+86,2)||b[84]>MaxPath||n!=Header+4*b[84])return false;Packet p;p.kind=Kind(b[5]);
    p.load={Get(b+8,8),Get(b+16,8),Get(b+24,8),uint32_t(Get(b+32,4))};p.source={Get(b+36,8),uint32_t(Get(b+44,4))};p.target={Get(b+48,8),uint32_t(Get(b+56,4))};
    p.state.revision=uint32_t(Get(b+60,4));p.state.sourceMs=uint32_t(Get(b+64,4));p.state.afterTransitionRevision=uint32_t(Get(b+68,4));
    p.observedMs=uint32_t(Get(b+72,4));p.age=uint16_t(Get(b+76,2));p.state.phase=PlayerHidingPhase(b[78]);p.state.invisible=(b[79]&1)!=0;
    p.state.nearestValid=(b[79]&2)!=0;p.state.seen=(b[79]&4)!=0;p.state.motionTracker=(b[79]&8)!=0;p.state.flags=uint32_t(Get(b+80,4));p.state.path.count=b[84];p.state.alienVariant=b[85];
    for(unsigned i=0;i<12;++i){uint32_t f=uint32_t(Get(b+88+4*i,4));std::memcpy(p.state.matrix+i,&f,4);}
    for(unsigned i=0;i<3;++i){uint32_t f=uint32_t(Get(b+136+4*i,4));std::memcpy(p.state.nearest+i,&f,4);}
    for(unsigned i=0;i<p.state.path.count;++i)p.state.path.ids[i]=uint32_t(Get(b+Header+4*i,4));if(!Valid(p))return false;out=p;return true;
}
}
