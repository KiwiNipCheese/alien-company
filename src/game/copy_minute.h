#pragma once
#include <algorithm>
#include <cstdint>
#include <string>
// What the log says once a minute about how the partner's copy walked (full_player_copy.cpp, player_channel.cpp). Numbers only: no names, no ids.
namespace aimp::copy_minute {
// Median, p95 and the largest of many values, in 64 steps.
struct Spread {
    static constexpr unsigned kBins=64;
    float step=1,top=0;uint32_t n=0,bins[kBins]{};
    explicit Spread(float s=1):step(s){}
    void Add(float v){if(!(v>=0))v=0;top=(std::max)(top,v);++n;++bins[(std::min)(kBins-1,unsigned((std::min)(v/step,1e6f)))];}
    float At(float share) const {   // upper edge of the step that holds it, never above the largest value
        uint32_t left=uint32_t(share*float(n));
        for(unsigned i=0;i<kBins;++i){if(left<bins[i])return i+1==kBins?top:(std::min)(top,float(i+1)*step);left-=bins[i];}
        return top;
    }
    void Clear(){*this=Spread(step);}
};
constexpr uint32_t kMs=60000;
struct Every {   // true once per kMs, the first time kMs after the first call
    uint32_t at=0;bool any=false;
    bool Due(uint32_t now){if(!any){any=true;at=now;return false;}if(uint32_t(now-at)<kMs)return false;at=now;return true;}
};
// The peer's movement samples as they arrive.
struct Arrivals {
    uint32_t n=0,last=0,longest=0,over100=0,over250=0,refused=0;const char* why="";bool any=false;
    void Took(uint32_t now){if(any){const uint32_t gap=now-last;longest=(std::max)(longest,gap);over100+=gap>100;over250+=gap>250;}any=true;last=now;++n;}
    void Refused(const char* reason){++refused;why=reason;}
    void Clear(){const auto keep=last;const bool had=any;*this={};last=keep;any=had;}
};
// Action slots as "8 11 14".
inline std::string Slots(uint64_t bits){
    std::string s;for(unsigned i=0;i<64;++i)if(bits>>i&1){if(!s.empty())s+=' ';s+=std::to_string(i);}
    return s.empty()?"none":s;
}
}
