#pragma once
#include "net/npc_position_wire.h"
#include "game/alien_activity_descriptor.h"

namespace aimp::alien_activity {
// Captured with the raw root/mode under CATHODE, never inferred from mode1/2
// or a cached pose. hidden77 includes the exact native action-vtable proof.
constexpr size_t Bytes=28;
struct Sample {
    uint32_t sourceMs=0;
    uint8_t actionType=0;
    bool hiddenBody=false,hiddenMode=false,hidden77=false;
    uint32_t actionRevision=0;
    float target[3]{};
    uint32_t speedIndex=0;
    AlienActivityDescriptor descriptor;
};
// Flags and action are independent native observations: an unhide can clear
// flags before the native action transition retires77.
inline bool Targeted(const Sample& s){return s.actionType==75||s.actionType==76;}
inline bool Valid(const Sample& s){return s.actionRevision&&s.hidden77==(s.actionType==77)&&
    npc_position::ValidVector(s.target)&&(Targeted(s)||(s.target[0]==0&&s.target[1]==0&&s.target[2]==0))&&
    (s.actionType==76?s.speedIndex<=2:s.speedIndex==0)&&
    (s.actionType==18?AlienActivityDescriptorValid(s.descriptor):AlienActivityDescriptorSame(s.descriptor,{}));}
inline bool Empty(const Sample& s){return !s.sourceMs&&!s.actionType&&!s.hiddenBody&&!s.hiddenMode&&!s.hidden77&&
    !s.actionRevision&&!s.target[0]&&!s.target[1]&&!s.target[2]&&!s.speedIndex&&AlienActivityDescriptorSame(s.descriptor,{});}
inline bool SameAction(const Sample& a,const Sample& b){return a.actionType==b.actionType&&
    a.actionRevision==b.actionRevision&&a.speedIndex==b.speedIndex&&!std::memcmp(a.target,b.target,12)&&
    AlienActivityDescriptorSame(a.descriptor,b.descriptor);}
inline bool Same(const Sample& a,const Sample& b){return a.sourceMs==b.sourceMs&&a.actionType==b.actionType&&
    a.hiddenBody==b.hiddenBody&&a.hiddenMode==b.hiddenMode&&a.hidden77==b.hidden77&&
    SameAction(a,b);}
inline void Rebase(Sample& s,uint32_t oldStart,uint32_t newStart){s.sourceMs=newStart+uint32_t(s.sourceMs-oldStart);}
inline void Encode(const Sample& s,uint8_t* out){npc_position::Put(out,s.sourceMs,4);
    out[4]=s.actionType;out[5]=s.hiddenBody;out[6]=s.hiddenMode;out[7]=s.hidden77;
    npc_position::Put(out+8,s.actionRevision,4);for(unsigned i=0;i<3;++i)npc_position::PutFloat(out+12+4*i,s.target[i]);
    npc_position::Put(out+24,s.speedIndex,4);}
// The descriptor extension is present only for action18. Other packets retain
// the fixed envelope and pose fragmentation budget. Every authored path stays
// complete; an over-budget combination is rejected by the outer codec.
inline size_t DescriptorBytes(const Sample& s){if(s.actionType!=18)return 0;
    size_t bytes=64;for(const auto& path:s.descriptor.references)bytes+=4*path.count;return bytes;}
inline void EncodeDescriptor(const Sample& s,uint8_t* out){
    const auto& d=s.descriptor;size_t at=4;
    for(unsigned i=0;i<4;++i){out[i]=uint8_t(d.references[i].count);
        for(unsigned j=0;j<d.references[i].count;++j){npc_position::Put(out+at,d.references[i].ids[j],4);at+=4;}}
    npc_position::PutFloat(out+at,d.scalar20);at+=4;
    for(auto value:d.keys){npc_position::Put(out+at,value,4);at+=4;}
    for(auto value:d.scalars38){npc_position::PutFloat(out+at,value);at+=4;}
    npc_position::Put(out+at,d.mask,4);npc_position::Put(out+at+4,d.flags,4);npc_position::Put(out+at+8,d.extra,4);
}
inline bool DecodeDescriptor(const uint8_t* in,size_t size,Sample& out,size_t& consumed){
    consumed=0;if(out.actionType!=18)return true;if(!in||size<64)return false;
    size_t bytes=64;for(unsigned i=0;i<4;++i){if(in[i]>entity_path::Path::Capacity||in[i]==1)return false;bytes+=4*in[i];}
    if(size<bytes)return false;auto& d=out.descriptor;d={};d.captured=true;size_t at=4;
    for(unsigned i=0;i<4;++i){auto& path=d.references[i];path.count=in[i];
        for(unsigned j=0;j<path.count;++j){path.ids[j]=uint32_t(npc_position::Get(in+at,4));at+=4;}}
    d.scalar20=npc_position::GetFloat(in+at);at+=4;
    for(auto& value:d.keys){value=uint32_t(npc_position::Get(in+at,4));at+=4;}
    for(auto& value:d.scalars38){value=npc_position::GetFloat(in+at);at+=4;}
    d.mask=uint32_t(npc_position::Get(in+at,4));d.flags=uint32_t(npc_position::Get(in+at+4,4));d.extra=uint32_t(npc_position::Get(in+at+8,4));
    if(!AlienActivityDescriptorValid(d))return false;consumed=bytes;return true;
}
inline bool Decode(const uint8_t* in,Sample& out){out={};if(!in||in[5]>1||in[6]>1||in[7]>1)return false;
    Sample s{uint32_t(npc_position::Get(in,4)),in[4],in[5]!=0,in[6]!=0,in[7]!=0};
    s.actionRevision=uint32_t(npc_position::Get(in+8,4));for(unsigned i=0;i<3;++i)s.target[i]=npc_position::GetFloat(in+12+4*i);
    s.speedIndex=uint32_t(npc_position::Get(in+24,4));
    // Action18 is validated after its bounded extension is decoded.
    if(s.actionType==18)s.descriptor.captured=true;
    if(!Empty(s)&&!Valid(s))return false;s.descriptor={};out=s;return true;}
}
