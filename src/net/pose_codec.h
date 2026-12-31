#pragma once
#include "game/evaluated_pose_rig.h"
#include "game/evaluated_pose_snapshot.h"
#include "net/bone_pose.h"
#include "net/crc32.h"
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>

// Compact closed-loop encoding of one evaluated model-space pose (channel7
// hkaPose model TRS) against its authored rig: topology plus local reference
// TRS. Both ends already hold the rig. Its key (evaluated_pose::ReferenceKey,
// the same FNV the native adapter pins) travels with every pose and must equal
// the receiver's own, so nothing about the rig is ever transmitted and no bone
// hash is repeated per frame.
//
// Bones are coded in index order (parents precede children). Per bone:
//  * rotation: the local rotation relative to the DECODED parent model
//    rotation, smallest-three with a rig-derived width (11..15 bits per
//    component, minus the packet's precision level), plus one sign bit so the
//    decoded model quaternion keeps the source's hemisphere. The decoder
//    composes parent*local exactly like the encoder, so rotation error never
//    accumulates down a chain: every bone is within one quantization step.
//  * translation: predicted as decoded parent + rotate(parent.q, reference
//    local t), the native syncModel composition (ComposeNativeModel). When the
//    prediction misses the source by more than ResidualToleranceM on any axis,
//    the residual is sent in 0.1 mm steps (6/10/16-bit classes) or, beyond
//    3.2 m, as the exact source floats. The encoder runs the decoder's
//    arithmetic, so a bone's position error never exceeds the tolerance.
//  * scale: predicted as parent.s * reference.s. Exceptions over
//    ScaleTolerance are exact floats (a per-packet flag; Joes never need one).
// This is presentation data for an admitted replica, never authority.
namespace aimp::pose_codec {

constexpr unsigned MaxBones=bones::MaxBones;
// Smallest-three widths. Every bone gets at least MinRotationBits; a bone whose
// subtree reaches further gets more, so that its worst rotation step moves the
// farthest descendant joint by at most LeverToleranceM. (Positions are closed
// loop regardless; wider rotations only make residual corrections rarer.)
constexpr unsigned MinRotationBits=11,MaxRotationBits=15,LowestRotationBits=8,Levels=4;
constexpr float LeverToleranceM=0.0005f;
constexpr float ResidualToleranceM=0.0004f,ResidualStepM=0.0001f,ScaleTolerance=0.0001f;
constexpr unsigned ResidualClassBits[3]={6,10,16};
// 2*sqrt(6)/(2^bits-1): the largest angle (radians) between a unit quaternion
// and its smallest-three reconstruction at this width. Components carry at
// most half a step each; rebuilding the largest one (>= 1/2) can double the
// error. 11 bits: 0.137 deg; 12: 0.069; 15: 0.009.
constexpr float RotationStepRadians(unsigned bits){return 4.8989795f/float((1u<<bits)-1);}

struct Rig {
    uint64_t key=0;unsigned count=0;
    uint32_t hashes[MaxBones]{};int16_t parents[MaxBones]{};
    bones::Trs reference[MaxBones];uint8_t bits[MaxBones]{};
};

// Validates topology and the authored reference, computes the rig key and the
// rig-derived rotation widths. A rig is usable only after this returns true.
inline bool Prepare(Rig& r){
    r.key=0;
    if(!r.count||r.count>MaxBones)return false;
    for(unsigned i=0;i<r.count;++i){
        if(!r.hashes[i]||r.parents[i]<-1||r.parents[i]>=int(i)||!bones::Valid(r.reference[i]))return false;
        for(unsigned j=0;j<i;++j)if(r.hashes[j]==r.hashes[i])return false;
    }
    const auto key=evaluated_pose::ReferenceKey(r.count,r.hashes,r.parents,r.reference);if(!key)return false;
    // Subtree reach: the longest reference chain below each joint.
    float reach[MaxBones]{};
    for(unsigned i=r.count;i-->0;){
        const auto p=r.parents[i];if(p<0)continue;
        const auto& t=r.reference[i].t;
        const float length=std::sqrt(t[0]*t[0]+t[1]*t[1]+t[2]*t[2]);
        reach[p]=(std::max)(reach[p],reach[i]+length);
    }
    for(unsigned i=0;i<r.count;++i){
        unsigned b=MinRotationBits;
        while(b<MaxRotationBits&&RotationStepRadians(b)*reach[i]>LeverToleranceM)++b;
        r.bits[i]=uint8_t(b);
    }
    // The widths are derived, not sent: the packet checksum covers them
    // (npc_pose_wire::Checksum), so a decoder that derived different widths
    // rejects instead of misparsing.
    r.key=key;return true;
}
inline unsigned BitsAt(const Rig& r,unsigned bone,unsigned level){
    const int b=int(r.bits[bone])-int(level);return unsigned(b<int(LowestRotationBits)?int(LowestRotationBits):b);
}

class BitWriter {
    uint8_t* out_;size_t cap_;size_t bits_=0;bool overflow_=false;
public:
    BitWriter(uint8_t* out,size_t cap):out_(out),cap_(cap){}
    void Put(uint32_t value,unsigned n){
        for(unsigned i=0;i<n;++i){const size_t byte=bits_>>3;
            if(byte>=cap_){overflow_=true;return;}
            if(!(bits_&7))out_[byte]=0;
            out_[byte]|=uint8_t(((value>>i)&1u)<<(bits_&7));++bits_;}
    }
    bool Overflow()const{return overflow_;}
    size_t Bytes()const{return (bits_+7)>>3;}
};
class BitReader {
    const uint8_t* in_;size_t size_;size_t bits_=0;bool overflow_=false;
public:
    BitReader(const uint8_t* in,size_t size):in_(in),size_(size){}
    uint32_t Get(unsigned n){
        uint32_t value=0;
        for(unsigned i=0;i<n;++i){const size_t byte=bits_>>3;
            if(byte>=size_){overflow_=true;return 0;}
            value|=uint32_t((in_[byte]>>(bits_&7))&1u)<<i;++bits_;}
        return value;
    }
    bool Overflow()const{return overflow_;}
    // Every byte consumed and the padding of the last one zero.
    bool Exhausted()const{
        if(overflow_||((bits_+7)>>3)!=size_)return false;
        return !(bits_&7)||!(in_[size_-1]>>(bits_&7));
    }
};

inline bool Normalize(float q[4]){
    const float n=q[0]*q[0]+q[1]*q[1]+q[2]*q[2]+q[3]*q[3];
    if(!std::isfinite(n)||n<1e-12f)return false;
    const float s=1.f/std::sqrt(n);for(unsigned j=0;j<4;++j)q[j]*=s;return true;
}
inline float Dot(const float a[4],const float b[4]){return a[0]*b[0]+a[1]*b[1]+a[2]*b[2]+a[3]*b[3];}
struct RotationCode {uint32_t index=0,c[3]{};};
// q must be unit length.
inline RotationCode Quantize(const float q[4],unsigned bits){
    RotationCode code;unsigned k=0;
    for(unsigned j=1;j<4;++j)if(std::fabs(q[j])>std::fabs(q[k]))k=j;
    const float sign=q[k]<0?-1.f:1.f;const uint32_t levels=(1u<<bits)-1;unsigned n=0;
    for(unsigned j=0;j<4;++j){if(j==k)continue;
        const float unit=(sign*q[j]*1.41421356f+1.f)*.5f; // [-1/sqrt2,1/sqrt2] -> [0,1]
        const float scaled=std::round(unit*float(levels));
        code.c[n++]=uint32_t((std::min)((std::max)(scaled,0.f),float(levels)));
    }
    code.index=k;return code;
}
inline void Dequantize(const RotationCode& code,unsigned bits,float q[4]){
    const float levels=float((1u<<bits)-1);float v[3],sum=0;
    for(unsigned n=0;n<3;++n){v[n]=(float(code.c[n])/levels*2.f-1.f)*.70710678f;sum+=v[n]*v[n];}
    const float largest=std::sqrt((std::max)(0.f,1.f-sum));unsigned n=0;
    for(unsigned j=0;j<4;++j)q[j]=j==code.index?largest:v[n++];
    Normalize(q); // |q|^2 = max(1, sum) for any code: never degenerate
}
inline void Conjugate(const float q[4],float out[4]){out[0]=-q[0];out[1]=-q[1];out[2]=-q[2];out[3]=q[3];}
// Translation and scale the decoder predicts for bone i from its decoded parent.
inline void Predict(const Rig& rig,unsigned i,const bones::Trs* decoded,float t[3],float s[3]){
    const auto p=rig.parents[i];const auto& reference=rig.reference[i];
    if(p<0){for(unsigned j=0;j<3;++j){t[j]=reference.t[j];s[j]=reference.s[j];}return;}
    const auto composed=evaluated_pose::ComposeNativeModel(decoded[p],reference);
    for(unsigned j=0;j<3;++j){t[j]=composed.t[j];s[j]=composed.s[j];}
}
inline bool ScaleOff(const float model[3],const float predicted[3]){
    for(unsigned j=0;j<3;++j)if(!(std::fabs(model[j]-predicted[j])<=ScaleTolerance))return true;return false;
}
// The scale half of ComposeNativeModel (out.s = parent.s * local.s), exactly.
inline void PredictScale(const Rig& rig,unsigned i,const bones::Trs* decoded,float s[3]){
    const auto p=rig.parents[i];const auto& reference=rig.reference[i];
    for(unsigned j=0;j<3;++j)s[j]=p<0?reference.s[j]:decoded[p].s[j]*reference.s[j];
}
// Scale is independent of rotation and translation (ComposeNativeModel never
// scales translation), so its closed loop runs first and decides the packet's
// scale flag. Fills decoded[].s with what the decoder will reconstruct.
inline bool ScaleExceptions(const Rig& rig,const bones::Trs* model,bones::Trs* decoded){
    bool any=false;
    for(unsigned i=0;i<rig.count;++i){float s[3];PredictScale(rig,i,decoded,s);
        const bool off=ScaleOff(model[i].s,s);any|=off;
        for(unsigned j=0;j<3;++j)decoded[i].s[j]=off?model[i].s[j]:s[j];}
    return any;
}
inline uint32_t FloatBits(float f){uint32_t n;memcpy(&n,&f,4);return n;}
inline float BitsFloat(uint32_t n){float f;memcpy(&f,&n,4);return f;}

struct EncodeStats {
    unsigned corrections=0,classes[4]{},scaleExceptions=0;
    float maxAngleRadians=0,maxPositionM=0;
};
// Writes the bone stream of `model` (rig.count bones) at `level`. `decoded`
// (rig.count entries) receives exactly what the decoder will reconstruct.
// scaleFlags reports whether per-bone scale flags were written (the packet's
// flag must say so). The caller guarantees bones::Valid for every input bone.
inline bool EncodeBones(const Rig& rig,const bones::Trs* model,unsigned level,BitWriter& w,
        bones::Trs* decoded,bool& scaleFlags,EncodeStats* stats=nullptr){
    scaleFlags=false;
    if(!rig.key||!model||!decoded||level>=Levels)return false;
    scaleFlags=ScaleExceptions(rig,model,decoded);
    for(unsigned i=0;i<rig.count;++i){
        auto& d=decoded[i];const auto& m=model[i];const auto p=rig.parents[i];
        float source[4]={m.q[0],m.q[1],m.q[2],m.q[3]};if(!Normalize(source))return false;
        float local[4];
        if(p<0)memcpy(local,source,sizeof(local));
        else{float inverse[4];Conjugate(decoded[p].q,inverse);bones::Mul(inverse,source,local);if(!Normalize(local))return false;}
        const unsigned bits=BitsAt(rig,i,level);const auto code=Quantize(local,bits);
        float dq[4];Dequantize(code,bits,dq);
        if(p<0)memcpy(d.q,dq,sizeof(dq));else{bones::Mul(decoded[p].q,dq,d.q);Normalize(d.q);}
        const bool flip=Dot(d.q,source)<0;if(flip)for(float& v:d.q)v=-v;
        w.Put(flip?1:0,1);w.Put(code.index,2);for(unsigned n=0;n<3;++n)w.Put(code.c[n],bits);
        float predicted[3],scale[3];Predict(rig,i,decoded,predicted,scale);
        float residual[3];bool send=false;
        for(unsigned j=0;j<3;++j){residual[j]=m.t[j]-predicted[j];send|=!(std::fabs(residual[j])<=ResidualToleranceM);}
        w.Put(send?1:0,1);
        if(!send)memcpy(d.t,predicted,sizeof(predicted));
        else{
            float steps[3],largest=0;
            for(unsigned j=0;j<3;++j){steps[j]=std::round(residual[j]/ResidualStepM);largest=(std::max)(largest,std::fabs(steps[j]));}
            unsigned klass=3;
            for(unsigned c=0;c<3;++c)if(largest<=float((1u<<(ResidualClassBits[c]-1))-1)){klass=c;break;}
            w.Put(klass,2);
            if(klass==3){for(unsigned j=0;j<3;++j){w.Put(FloatBits(m.t[j]),32);d.t[j]=m.t[j];}}
            else{const unsigned width=ResidualClassBits[klass];const int32_t bias=int32_t((1u<<(width-1))-1);
                for(unsigned j=0;j<3;++j){const int32_t k=int32_t(steps[j]);w.Put(uint32_t(k+bias),width);
                    d.t[j]=predicted[j]+float(k)*ResidualStepM;}}
            if(stats){++stats->corrections;++stats->classes[klass];}
        }
        // decoded[i].s was settled by ScaleExceptions (the same prediction);
        // only its flag and exact value are written here.
        if(scaleFlags){const bool off=ScaleOff(m.s,scale);w.Put(off?1:0,1);
            if(off){for(unsigned j=0;j<3;++j)w.Put(FloatBits(m.s[j]),32);if(stats)++stats->scaleExceptions;}}
        d.t[3]=0;d.s[3]=0;
        if(stats){ // diagnostics only (tests): double precision, against the unnormalized source
            double dot=0,nd=0,nm=0,e=0;
            for(unsigned j=0;j<4;++j){dot+=double(d.q[j])*m.q[j];nd+=double(d.q[j])*d.q[j];nm+=double(m.q[j])*m.q[j];}
            const double c=(std::min)(1.0,std::fabs(dot)/std::sqrt(nd*nm));
            stats->maxAngleRadians=(std::max)(stats->maxAngleRadians,float(2*std::acos(c)));
            for(unsigned j=0;j<3;++j)e+=(double(d.t[j])-m.t[j])*(double(d.t[j])-m.t[j]);
            stats->maxPositionM=(std::max)(stats->maxPositionM,float(std::sqrt(e)));
        }
        if(w.Overflow())return false;
    }
    return !w.Overflow();
}
inline bool DecodeBones(const Rig& rig,unsigned level,bool scaleFlags,BitReader& r,bones::Trs* out){
    if(!rig.key||!out||level>=Levels)return false;
    for(unsigned i=0;i<rig.count;++i){
        auto& d=out[i];const auto p=rig.parents[i];const unsigned bits=BitsAt(rig,i,level);
        const bool flip=r.Get(1)!=0;RotationCode code;code.index=r.Get(2);
        for(unsigned n=0;n<3;++n)code.c[n]=r.Get(bits);
        float dq[4];Dequantize(code,bits,dq);
        if(p<0)memcpy(d.q,dq,sizeof(dq));else{bones::Mul(out[p].q,dq,d.q);Normalize(d.q);}
        if(flip)for(float& v:d.q)v=-v;
        float predicted[3],scale[3];Predict(rig,i,out,predicted,scale);
        if(r.Get(1)){
            const unsigned klass=r.Get(2);
            if(klass==3){for(unsigned j=0;j<3;++j)d.t[j]=BitsFloat(r.Get(32));}
            else{const unsigned width=ResidualClassBits[klass];const uint32_t bias=(1u<<(width-1))-1;
                for(unsigned j=0;j<3;++j){const uint32_t v=r.Get(width);if(v>2*bias)return false;
                    d.t[j]=predicted[j]+float(int32_t(v)-int32_t(bias))*ResidualStepM;}}
        }else memcpy(d.t,predicted,sizeof(predicted));
        if(scaleFlags&&r.Get(1)){for(unsigned j=0;j<3;++j)d.s[j]=BitsFloat(r.Get(32));}
        else memcpy(d.s,scale,sizeof(scale));
        d.t[3]=0;d.s[3]=0;
        if(r.Overflow()||!bones::Valid(d))return false;
    }
    return !r.Overflow();
}
// Reflected CRC-32 (the npc_snapshot::Checksum polynomial), chainable.
inline uint32_t CrcUpdate(uint32_t crc,const uint8_t* p,size_t n){
    return crc32::Update(crc,p,n);
}
}
