#pragma once
#include "net/npc_position_wire.h"
namespace aimp::npc_paired {
constexpr uint32_t Magic=0x31525041;
constexpr size_t HeaderBytes=80,MaxBytes=HeaderBytes+entity_path::Path::Capacity*4;
enum class Kind:uint8_t {State=1,Applied=2,Mash=3,MashApplied=4,Abort=5,Window=6};   // Window: npc_paired_window.h; an older peer refuses it alone
enum class Victim:uint8_t {HostPlayer=1,ClientPlayer=2};
enum class Phase:uint8_t {Begin=1,Active=2,Ended=3};
enum class End:uint8_t {Unknown=0,NativeBreak=1,Dead=2,NativeComplete=3};
struct Event {
    uint32_t eventSequence=0;uint64_t actionRevision=0;
    entity_path::Path path;uint32_t incarnation=0,sampleTimeMs=0;
    uint32_t descriptorIndex=0;uint64_t descriptorKey=0;uint32_t kindMask=0;
    Victim victim=Victim::HostPlayer;Phase phase=Phase::Begin;End end=End::Unknown;
    bool window=false;   // host only, not in a State: its Joe strangles now
};
struct Packet {Kind kind=Kind::State;npc_position::Epoch epoch;Event event;uint32_t mashRevision=0;};
inline bool SameAction(const Event& a,const Event& b){
    return a.actionRevision==b.actionRevision&&a.incarnation==b.incarnation&&npc_position::SamePath(a.path,b.path)&&
        a.descriptorIndex==b.descriptorIndex&&a.descriptorKey==b.descriptorKey&&a.kindMask==b.kindMask&&a.victim==b.victim;
}
inline bool Valid(const Packet& p){
    const auto& e=p.event;
    return p.epoch.Valid()&&uint8_t(p.kind)>=1&&uint8_t(p.kind)<=6&&(p.kind!=Kind::Window||e.phase==Phase::Active)&&e.eventSequence&&e.actionRevision&&e.incarnation&&
        npc_position::ValidPath(e.path)&&e.descriptorIndex<=24&&e.descriptorKey&&e.kindMask&&!(e.kindMask&~15u)&&
        (e.victim==Victim::HostPlayer||e.victim==Victim::ClientPlayer)&&uint8_t(e.phase)>=1&&uint8_t(e.phase)<=3&&
        uint8_t(e.end)<=3&&(e.phase==Phase::Ended||e.end==End::Unknown)&&
        ((p.kind==Kind::Mash||p.kind==Kind::MashApplied)?p.mashRevision&&e.victim==Victim::ClientPlayer&&e.phase!=Phase::Ended:!p.mashRevision);
}
inline size_t Encode(const Packet& p,uint8_t* out,size_t capacity){
    if(!out||!Valid(p))return 0;const auto& e=p.event;const size_t n=HeaderBytes+e.path.count*4;if(capacity<n)return 0;
    memset(out,0,n);npc_position::Put(out,Magic,4);out[4]=1;out[5]=uint8_t(p.kind);npc_position::PutEpoch(out+8,p.epoch);
    npc_position::Put(out+32,e.eventSequence,4);npc_position::Put(out+36,e.actionRevision,8);npc_position::Put(out+44,e.incarnation,4);
    npc_position::Put(out+48,e.sampleTimeMs,4);npc_position::Put(out+52,e.descriptorIndex,4);npc_position::Put(out+56,e.descriptorKey,8);
    out[64]=uint8_t(e.victim);out[65]=uint8_t(e.phase);out[66]=uint8_t(e.end);out[67]=uint8_t(e.path.count);
    npc_position::Put(out+68,e.kindMask,4);npc_position::Put(out+72,p.mashRevision,4);
    for(unsigned i=0;i<e.path.count;++i)npc_position::Put(out+HeaderBytes+i*4,e.path.ids[i],4);return n;
}
inline bool Decode(const uint8_t* data,size_t size,Packet& out){
    out={};if(!data||size<HeaderBytes||size>MaxBytes||npc_position::Get(data,4)!=Magic||data[4]!=1||data[6]||data[7]||
       npc_position::Get(data+76,4)||data[67]>entity_path::Path::Capacity||size!=HeaderBytes+size_t(data[67])*4)return false;
    Packet p;p.kind=Kind(data[5]);p.epoch=npc_position::GetEpoch(data+8);auto& e=p.event;
    e.eventSequence=uint32_t(npc_position::Get(data+32,4));e.actionRevision=npc_position::Get(data+36,8);
    e.incarnation=uint32_t(npc_position::Get(data+44,4));e.sampleTimeMs=uint32_t(npc_position::Get(data+48,4));
    e.descriptorIndex=uint32_t(npc_position::Get(data+52,4));e.descriptorKey=npc_position::Get(data+56,8);
    e.victim=Victim(data[64]);e.phase=Phase(data[65]);e.end=End(data[66]);e.path.count=data[67];
    e.kindMask=uint32_t(npc_position::Get(data+68,4));p.mashRevision=uint32_t(npc_position::Get(data+72,4));
    for(unsigned i=0;i<e.path.count;++i)e.path.ids[i]=uint32_t(npc_position::Get(data+HeaderBytes+i*4,4));
    if(!Valid(p))return false;out=p;return true;
}
}
