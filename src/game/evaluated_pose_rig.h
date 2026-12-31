#pragma once
#include "net/bone_pose.h"

namespace aimp::evaluated_pose {
// Retail channel7 layout shared by the player and authored Android adapters.
// These helpers only read; hkaPose storage never becomes replica-owned memory.
struct Rig {
    uint32_t resource=0,rig=0,skeleton=0,pose=0,model=0,count=0,reference=0;
    uint32_t hashEntries=0,hashValues=0,parentArray=0;
    uint32_t hashes[bones::MaxBones]{};int16_t parents[bones::MaxBones]{};
};
template<class Word,class Copy> bool Read(uintptr_t base,uintptr_t body,Rig& r,Word word,Copy copy){
    r={};r.resource=word(body+0x718);r.pose=word(body+0x63C);
    const auto animated=word(body+0x61C);
    if(!r.resource||!r.pose||!animated||word(animated)!=base+0x102940C)return false;
    r.rig=word(r.resource+0x24);r.skeleton=word(r.pose);
    if(!r.rig||!r.skeleton||word(r.rig+0x38)!=r.skeleton||word(animated+0x1C)!=r.skeleton)return false;
    r.count=word(r.skeleton+0x1C);r.model=word(r.pose+0x10);r.reference=word(r.skeleton+0x24);
    if(!r.model||!r.count||r.count>bones::MaxBones||word(r.rig+0x80)!=r.count||word(r.pose+0x14)!=r.count||
       word(r.skeleton+0x10)!=r.count||!r.reference||word(r.skeleton+0x28)!=r.count)return false;
    r.hashEntries=word(r.rig+0x78);r.hashValues=word(r.rig+0x7C);r.parentArray=word(r.skeleton+0xC);
    uint32_t entries[bones::MaxBones*2]{},values[bones::MaxBones]{};
    if(!r.hashEntries||!r.hashValues||!r.parentArray||!copy(r.hashEntries,entries,r.count*8)||
       !copy(r.hashValues,values,r.count*4)||!copy(r.parentArray,r.parents,r.count*2))return false;
    for(unsigned i=0;i<r.count;++i){
        const auto value=entries[i*2+1];if(value>=r.count)return false;
        const auto bone=values[value];if(bone>=r.count||r.hashes[bone]||!entries[i*2])return false;
        r.hashes[bone]=entries[i*2];
    }
    for(unsigned i=0;i<r.count;++i)if(r.parents[i]<-1||r.parents[i]>=int(i))return false;
    return word(body+0x718)==r.resource&&word(body+0x63C)==r.pose;
}
template<class Word> bool Still(uintptr_t body,const Rig& r,Word word){
    return word(body+0x718)==r.resource&&word(body+0x63C)==r.pose&&word(r.pose)==r.skeleton&&
        word(r.pose+0x10)==r.model&&word(r.pose+0x14)==r.count&&word(r.resource+0x24)==r.rig&&
        word(r.rig+0x38)==r.skeleton&&word(r.skeleton+0x24)==r.reference&&word(r.skeleton+0x28)==r.count&&
        word(r.skeleton+0x1C)==r.count&&word(r.skeleton+0x10)==r.count&&word(r.rig+0x80)==r.count&&
        word(r.rig+0x78)==r.hashEntries&&word(r.rig+0x7C)==r.hashValues&&word(r.skeleton+0xC)==r.parentArray;
}
// Ordered topology + authored local reference TRS. Excludes process pointers,
// padding, mutable animation and quaternion sign (q and -q encode one rotation).
// This is a compatibility key, not an authentication primitive. The pose codec
// (net/pose_codec.h) derives its bit allocation and predictions from exactly
// the data this key covers, so equal keys mean equal decoders on both ends.
inline uint64_t ReferenceKey(unsigned count,const uint32_t* hashes,const int16_t* parents,const bones::Trs* reference){
    if(!count||count>bones::MaxBones||!hashes||!parents||!reference)return 0;
    uint64_t h=14695981039346656037ULL;
    auto add=[&](uint32_t v){for(unsigned b=0;b<4;++b){h^=uint8_t(v>>(b*8));h*=1099511628211ULL;}};
    auto scalar=[&](float v){if(v==0)v=0;uint32_t bits;memcpy(&bits,&v,4);add(bits);};
    add(1);add(count);
    for(unsigned i=0;i<count;++i){
        auto& t=reference[i];if(!bones::Valid(t))return 0;
        add(hashes[i]);add(uint32_t(int32_t(parents[i])));
        for(unsigned j=0;j<3;++j)scalar(t.t[j]);
        bool negative=false;for(int j=3;j>=0;--j)if(t.q[j]!=0){negative=t.q[j]<0;break;}
        for(float q:t.q)scalar(negative?-q:q);
        for(unsigned j=0;j<3;++j)scalar(t.s[j]);
    }
    return h?h:1;
}
template<class Copy> uint64_t Key(const Rig& r,Copy copy){
    bones::Trs reference[bones::MaxBones];
    if(!r.count||r.count>bones::MaxBones||!copy(r.reference,reference,r.count*sizeof(bones::Trs)))return 0;
    return ReferenceKey(r.count,r.hashes,r.parents,reference);
}
}
