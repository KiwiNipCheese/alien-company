#pragma once
#include "net/npc_position_wire.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>

namespace aimp::alien_drive {
// Cumulative full vertical command after the source native support/solver and
// coupled XYZ norm limit: read-back velocityY * that785160call's dt. This is a
// commanded step, not proof of physical travel. Source gravity is included;
// the receiver suppresses only its duplicate263addition at pre-collision input.
// Every reset/unsupported phase or capture gap starts a new segment. Gravity
// is phase evidence only: both branches contribute to the same full outcome.
// The envelope supplies exact authority, load generation and incarnation.
constexpr size_t Bytes=40;
constexpr uint8_t Version=2;
// Retail native norm cap is100. The reciprocal/Newton SIMD approximation is
// observed a few ULP above it; one ppm admits only that numeric roundoff.
constexpr double NativeNormCap=100.,NativeNormRoundoff=0.0001;
struct Sample {
    uint32_t sequence=0,segment=0,sourceMs=0;
    bool ordinary=false,gravity=false;
    double displacement=0,simulationSeconds=0;
};
inline bool Valid(const Sample& s){return s.sequence&&s.segment&&
    std::isfinite(s.displacement)&&std::fabs(s.displacement)<=1000000.0&&
    std::isfinite(s.simulationSeconds)&&s.simulationSeconds>=0&&s.simulationSeconds<=86400&&
    std::fabs(s.displacement)<=(NativeNormCap+NativeNormRoundoff)*s.simulationSeconds+0.0001&&
    (s.ordinary||(!s.gravity&&s.displacement==0&&s.simulationSeconds==0));}
inline bool Same(const Sample& a,const Sample& b){return a.sequence==b.sequence&&a.segment==b.segment&&
    a.sourceMs==b.sourceMs&&a.ordinary==b.ordinary&&a.gravity==b.gravity&&
    a.displacement==b.displacement&&a.simulationSeconds==b.simulationSeconds;}
inline void PutDouble(uint8_t* p,double v){uint64_t n=0;std::memcpy(&n,&v,8);npc_position::Put(p,n,8);}
inline double GetDouble(const uint8_t* p){const uint64_t n=npc_position::Get(p,8);double v=0;std::memcpy(&v,&n,8);return v;}
inline size_t Encode(const Sample& s,uint8_t* out,size_t capacity){
    if(!out||capacity<Bytes||!Valid(s))return 0;std::memset(out,0,Bytes);
    npc_position::Put(out,0x31565244,4);out[4]=Version;out[5]=s.ordinary;out[6]=s.gravity;
    npc_position::Put(out+8,s.sequence,4);npc_position::Put(out+12,s.segment,4);npc_position::Put(out+16,s.sourceMs,4);
    PutDouble(out+24,s.displacement);PutDouble(out+32,s.simulationSeconds);return Bytes;
}
inline bool Decode(const uint8_t* in,size_t size,Sample& out){out={};
    if(!in||size!=Bytes||npc_position::Get(in,4)!=0x31565244||in[4]!=Version||in[5]>1||in[6]>1||in[7]||npc_position::Get(in+20,4))return false;
    Sample s{uint32_t(npc_position::Get(in+8,4)),uint32_t(npc_position::Get(in+12,4)),uint32_t(npc_position::Get(in+16,4)),in[5]!=0,in[6]!=0,GetDouble(in+24),GetDouble(in+32)};
    if(!Valid(s))return false;out=s;return true;
}
struct Selected {Sample sample;uint32_t time=0;bool valid=false,interpolated=false;};
class Buffer {
    std::array<Sample,32> rows_{};unsigned count_=0;
public:
    void Clear(){count_=0;}
    bool Push(const Sample& s){
        if(!Valid(s))return false;
        if(count_){const auto& last=rows_[count_-1];
            if(s.sequence==last.sequence)return Same(s,last);
            if(!npc_position::Newer(s.sequence,last.sequence)||int32_t(s.sourceMs-last.sourceMs)<0||s.segment<last.segment)return false;
            if(s.segment==last.segment&&(s.ordinary!=last.ordinary||s.simulationSeconds<last.simulationSeconds))return false;
            if(s.segment==last.segment&&std::fabs(s.displacement-last.displacement)>
               (NativeNormCap+NativeNormRoundoff)*(s.simulationSeconds-last.simulationSeconds)+0.0001)return false;
            // Multiple actual native calls can share a millisecond; retain the
            // newest complete cumulative value without inventing elapsed time.
            if(s.sourceMs==last.sourceMs){rows_[count_-1]=s;return true;}
        }
        if(count_==rows_.size()){std::move(rows_.begin()+1,rows_.end(),rows_.begin());--count_;}
        rows_[count_++]=s;return true;
    }
    Selected At(uint32_t tick)const{
        Selected out;if(!count_)return out;const auto& first=rows_[0];const auto& last=rows_[count_-1];
        if(int32_t(tick-first.sourceMs)<0)return out;
        if(int32_t(tick-last.sourceMs)>=0){out.sample=last;out.time=last.sourceMs;out.valid=last.ordinary&&uint32_t(tick-last.sourceMs)<=250;return out;}
        for(unsigned i=1;i<count_;++i){const auto& a=rows_[i-1];const auto& b=rows_[i];if(int32_t(tick-b.sourceMs)>0)continue;
            if(tick==b.sourceMs){out.sample=b;out.time=tick;out.valid=b.ordinary;return out;}
            const auto span=uint32_t(b.sourceMs-a.sourceMs);
            if(!span||span>250||a.segment!=b.segment||!a.ordinary||!b.ordinary)return out;
            const double alpha=double(uint32_t(tick-a.sourceMs))/span;out.sample=a;
            out.sample.displacement+=alpha*(b.displacement-a.displacement);
            out.sample.simulationSeconds+=alpha*(b.simulationSeconds-a.simulationSeconds);
            out.sample.gravity=b.gravity; // newest authentic endpoint evidence
            out.time=tick;out.valid=out.interpolated=true;return out;
        }return out;
    }
};
struct Cursor {
    uint32_t segment=0,time=0;double displacement=0;bool primed=false;
    void Reset(){*this={};}
    bool Spend(const Selected& s,double& metres){metres=0;
        if(!s.valid||!Valid(s.sample)){Reset();return false;}
        if(primed&&s.sample.segment==segment&&int32_t(s.time-time)<0)return false;
        const auto elapsed=uint32_t(s.time-time);
        if(!primed||s.sample.segment!=segment||elapsed>250){segment=s.sample.segment;time=s.time;displacement=s.sample.displacement;primed=true;return false;}
        if(!elapsed)return false;
        metres=s.sample.displacement-displacement;time=s.time;displacement=s.sample.displacement;
        return std::isfinite(metres);
    }
};
}
