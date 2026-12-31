#pragma once
#include "net/bone_pose.h"

namespace aimp::evaluated_pose {
// Retail7BA090 syncModel: unlike generic scaled-TRS composition, translation
// is rotate(parent.q,local.t)+parent.t WITHOUT parent scale. Preserve its
// quaternion formula (including norm roundoff); scale still multiplies.
inline bones::Trs ComposeNativeModel(const bones::Trs& parent,const bones::Trs& local){
    bones::Trs out;
    const float dot=parent.q[0]*local.t[0]+parent.q[1]*local.t[1]+parent.q[2]*local.t[2];
    const float diagonal=parent.q[3]*parent.q[3]-.5f;
    for(unsigned j=0;j<3;++j){
        const float cross=parent.q[(j+1)%3]*local.t[(j+2)%3]-parent.q[(j+2)%3]*local.t[(j+1)%3];
        out.t[j]=2.f*(dot*parent.q[j]+diagonal*local.t[j]+parent.q[3]*cross)+parent.t[j];
        out.s[j]=parent.s[j]*local.s[j];
    }
    bones::Mul(parent.q,local.q,out.q);return out;
}
// Only independent output is written. Caller supplies a completed native phase
// snapshot, topology and authored references. model may alias out. Bit1 means
// local dirty; bit2 means model dirty. Global modelInSync matches pose+28.
inline bool SnapshotModel(unsigned count,const int16_t* parents,bool modelInSync,
        const uint32_t* flags,const bones::Trs* model,const bones::Trs* local,
        const bones::Trs* reference,bones::Trs* out,unsigned& fallbacks,unsigned& composed){
    fallbacks=composed=0;
    if(!count||count>bones::MaxBones||!parents||!flags||!model||!local||!reference||!out||local==out)return false;
    for(unsigned i=0;i<count;++i){
        const auto parent=parents[i];if(parent<-1||parent>=int(i))return false;
        const bool dirty=!modelInSync&&(flags[i]&2)!=0;
        if(dirty&&(flags[i]&1))return false; // Neither space has authoritative data.
        bones::Trs value=dirty?local[i]:model[i];bool fromLocal=dirty;
        if(!bones::Valid(value)){
            // Same unused-helper policy as getter capture: authored fallback
            // affects only the packet; never normalize/repair native storage.
            if(!bones::Valid(reference[i]))return false;
            value=reference[i];fromLocal=true;++fallbacks;
        }
        if(fromLocal&&parent>=0)value=ComposeNativeModel(out[parent],value);
        if(dirty)++composed;
        if(!bones::Valid(value))return false;out[i]=value;
    }return true;
}
}
