#pragma once
#include <cstdint>
#include <cstddef>
#include <cstring>
#include <cmath>

namespace aimp::bones {
constexpr unsigned MaxBones=256;
// CPU Havok TRS, not skinning matrices or engine pointers. Padding is not sent.
struct alignas(16) Trs {float t[4]={0,0,0,0},q[4]={0,0,0,1},s[4]={1,1,1,0};};
static_assert(sizeof(Trs)==48);
struct Frame {uint32_t sequence=0,count=0;uint32_t hash[MaxBones]={};Trs model[MaxBones];};
constexpr size_t HeaderBytes=16,BoneBytes=44,MaxBytes=HeaderBytes+MaxBones*BoneBytes;
inline bool Valid(const Trs& v){
    float norm=0;
    for(unsigned j=0;j<3;++j)if(!std::isfinite(v.t[j]) || std::fabs(v.t[j])>1000 ||
        !std::isfinite(v.s[j]) || v.s[j]<0.001f || v.s[j]>100)return false;
    for(float q:v.q){if(!std::isfinite(q))return false;norm+=q*q;}
    return std::fabs(norm-1.f)<0.02f;
}
inline bool Valid(const Frame& f){
    if(!f.count || f.count>MaxBones)return false;
    for(unsigned i=0;i<f.count;++i){
        if(!f.hash[i] || !Valid(f.model[i]))return false;
        for(unsigned j=0;j<i;++j)if(f.hash[i]==f.hash[j])return false;
    }return true;
}
inline void Put(uint8_t* p,uint32_t n){for(unsigned i=0;i<4;++i)p[i]=uint8_t(n>>(i*8));}
inline uint32_t Get(const uint8_t* p){uint32_t n=0;for(unsigned i=0;i<4;++i)n|=uint32_t(p[i])<<(i*8);return n;}
inline void PutFloat(uint8_t* p,float f){uint32_t n;memcpy(&n,&f,4);Put(p,n);}
inline float GetFloat(const uint8_t* p){uint32_t n=Get(p);float f;memcpy(&f,&n,4);return f;}
inline size_t Encode(const Frame& f,uint8_t* out,size_t capacity){
    if(!out || !Valid(f))return 0;
    const size_t size=HeaderBytes+f.count*BoneBytes;if(capacity<size)return 0;
    Put(out,0x45534F50);Put(out+4,1);Put(out+8,f.sequence);Put(out+12,f.count);
    for(unsigned i=0;i<f.count;++i){auto p=out+HeaderBytes+i*BoneBytes;Put(p,f.hash[i]);p+=4;
        for(unsigned j=0;j<3;++j,p+=4)PutFloat(p,f.model[i].t[j]);
        for(unsigned j=0;j<4;++j,p+=4)PutFloat(p,f.model[i].q[j]);
        for(unsigned j=0;j<3;++j,p+=4)PutFloat(p,f.model[i].s[j]);
    }return size;
}
inline bool Decode(const uint8_t* in,size_t size,Frame& out){
    if(!in || size<HeaderBytes || Get(in)!=0x45534F50 || Get(in+4)!=1)return false;
    const unsigned count=Get(in+12);
    if(!count || count>MaxBones || size!=HeaderBytes+count*BoneBytes)return false;
    Frame f;f.sequence=Get(in+8);f.count=count;
    for(unsigned i=0;i<count;++i){auto p=in+HeaderBytes+i*BoneBytes;f.hash[i]=Get(p);p+=4;
        for(unsigned j=0;j<3;++j,p+=4)f.model[i].t[j]=GetFloat(p);
        for(unsigned j=0;j<4;++j,p+=4)f.model[i].q[j]=GetFloat(p);
        for(unsigned j=0;j<3;++j,p+=4)f.model[i].s[j]=GetFloat(p);
    }if(!Valid(f))return false;out=f;return true;
}
inline void Rotate(const float q[4],const float v[3],float out[3]){
    float c[3]={q[1]*v[2]-q[2]*v[1],q[2]*v[0]-q[0]*v[2],q[0]*v[1]-q[1]*v[0]};
    float d[3]={q[1]*c[2]-q[2]*c[1],q[2]*c[0]-q[0]*c[2],q[0]*c[1]-q[1]*c[0]};
    for(unsigned j=0;j<3;++j)out[j]=v[j]+2*(q[3]*c[j]+d[j]);
}
inline void Mul(const float a[4],const float b[4],float out[4]){
    for(unsigned i=0;i<3;++i)out[i]=a[3]*b[i]+b[3]*a[i]+a[(i+1)%3]*b[(i+2)%3]-a[(i+2)%3]*b[(i+1)%3];
    out[3]=a[3]*b[3]-a[0]*b[0]-a[1]*b[1]-a[2]*b[2];
}
inline Trs Relative(const Trs& parent,const Trs& child){
    Trs out;float inverse[4]={-parent.q[0],-parent.q[1],-parent.q[2],parent.q[3]},delta[3];
    for(unsigned j=0;j<3;++j)delta[j]=child.t[j]-parent.t[j];
    Rotate(inverse,delta,out.t);Mul(inverse,child.q,out.q);
    for(unsigned j=0;j<3;++j){out.t[j]/=parent.s[j];out.s[j]=child.s[j]/parent.s[j];}return out;
}
inline Trs Compose(const Trs& parent,const Trs& local){
    Trs out;float scaled[3];for(unsigned j=0;j<3;++j)scaled[j]=local.t[j]*parent.s[j];
    Rotate(parent.q,scaled,out.t);Mul(parent.q,local.q,out.q);
    for(unsigned j=0;j<3;++j){out.t[j]+=parent.t[j];out.s[j]=parent.s[j]*local.s[j];}return out;
}
// Direct model-space transfer for shared bones; extra facial/helper bones keep
// their current native parent-relative transforms. No bind or controller graft.
inline bool Map(const Frame& source,unsigned count,const uint32_t* hashes,const int16_t* parents,
                const Trs* native,Trs* out,unsigned& matched,const Trs* reference=nullptr){
    matched=0;if(!Valid(source) || !count || count>MaxBones || !hashes || !parents || !native || !out || native==out)return false;
    for(unsigned i=0;i<count;++i){
        if(!hashes[i] || parents[i]<-1 || parents[i]>=int(i))return false;
        for(unsigned j=0;j<i;++j)if(hashes[j]==hashes[i])return false;
        int shared=-1;for(unsigned j=0;j<source.count;++j)if(hashes[i]==source.hash[j]){shared=int(j);break;}
        if(shared>=0){out[i]=source.model[shared];++matched;}
        else if(parents[i]<0)out[i]=native[i];
        else if(Valid(native[i]) && Valid(native[parents[i]]))out[i]=Compose(out[parents[i]],Relative(native[parents[i]],native[i]));
        // Retail Ricardo has unused facial bones with zero quaternions, even
        // marked model-valid. Use their authored local bind pose in our output
        // only; never try to normalize zero or repair the engine's buffer.
        else if(reference && Valid(reference[i]))out[i]=Compose(out[parents[i]],reference[i]);
        else return false;
        if(!Valid(out[i]))return false;
    }return matched!=0;
}
}
