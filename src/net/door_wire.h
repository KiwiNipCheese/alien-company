#pragma once
#include "game/entity_path.h"
#include <array>
#include <cstddef>
#include <cstdint>

namespace aimp::door_wire {
// Explicit little-endian payload. No pointers or native door flag words.
// Transport must establish a shared epoch and a trusted host before Begin.
struct Epoch {
    uint64_t session=0,load=0;
    std::array<uint8_t,32> manifest{};
    bool operator==(const Epoch&) const=default;
    bool Valid() const {bool hash=false;for(auto n:manifest)hash|=n!=0;return session&&load&&hash;}
};
struct State {Epoch epoch;uint64_t revision=0;entity_path::Path path;bool open=false,locked=false;};
constexpr size_t HeaderBytes=64,MaxBytes=HeaderBytes+4*entity_path::Path::Capacity;
inline bool Valid(const State& s){
    if(!s.epoch.Valid()||!s.revision||s.path.count<2||s.path.count>s.path.Capacity||s.path.ids[0]!=0x4AF05BFE)return false;
    for(unsigned i=0;i<s.path.count;++i)if(!s.path.ids[i])return false;
    return true;
}
inline void Put(uint8_t* p,uint64_t n,unsigned bytes){for(unsigned i=0;i<bytes;++i)p[i]=uint8_t(n>>(8*i));}
inline uint64_t Get(const uint8_t* p,unsigned bytes){uint64_t n=0;for(unsigned i=0;i<bytes;++i)n|=uint64_t(p[i])<<(8*i);return n;}
inline size_t Encode(const State& s,uint8_t* out,size_t capacity){
    const size_t n=HeaderBytes+4*s.path.count;
    if(!out||!Valid(s)||capacity<n)return 0;
    Put(out,0x31524F44,4);out[4]=2;out[5]=uint8_t(s.path.count);out[6]=s.open?1:0;out[7]=s.locked?1:0;
    Put(out+8,s.epoch.session,8);Put(out+16,s.epoch.load,8);Put(out+24,s.revision,8);
    for(unsigned i=0;i<32;++i)out[32+i]=s.epoch.manifest[i];
    for(unsigned i=0;i<s.path.count;++i)Put(out+HeaderBytes+4*i,s.path.ids[i],4);
    return n;
}
inline bool Decode(const uint8_t* in,size_t n,State& out){
    out={};
    if(!in||n<HeaderBytes||n>MaxBytes||Get(in,4)!=0x31524F44||in[4]!=2||in[6]>1||in[7]>1||n!=HeaderBytes+4*in[5])return false;
    State s;s.path.count=in[5];s.open=in[6]!=0;s.locked=in[7]!=0;s.epoch.session=Get(in+8,8);s.epoch.load=Get(in+16,8);s.revision=Get(in+24,8);
    if(s.path.count>s.path.Capacity)return false;
    for(unsigned i=0;i<32;++i)s.epoch.manifest[i]=in[32+i];
    for(unsigned i=0;i<s.path.count;++i)s.path.ids[i]=uint32_t(Get(in+HeaderBytes+4*i,4));
    if(!Valid(s))return false;out=s;return true;
}
inline bool SamePath(const entity_path::Path& a,const entity_path::Path& b){
    if(a.count!=b.count)return false;for(unsigned i=0;i<a.count;++i)if(a.ids[i]!=b.ids[i])return false;return true;
}
enum class Result {Accepted,Duplicate,Stale,Conflict,Invalid,Inactive,WrongHost,WrongEpoch,Full};
// A successful Accept only admits desired state. It is NOT native application.
// Keep the latest desired state until the native adapter confirms or refuses it.
class Receiver {
    struct Entry {entity_path::Path path;uint64_t revision=0;bool open=false,locked=false;};
    std::array<Entry,128> entries_{};unsigned count_=0;Epoch epoch_{};uint64_t host_=0;
public:
    void Reset(){count_=0;epoch_={};host_=0;}
    bool Begin(uint64_t host,Epoch epoch){Reset();if(!host||!epoch.Valid())return false;host_=host;epoch_=epoch;return true;}
    Result Accept(uint64_t sender,const State& s){
        if(!host_)return Result::Inactive;if(sender!=host_)return Result::WrongHost;
        if(!Valid(s))return Result::Invalid;if(!(s.epoch==epoch_))return Result::WrongEpoch;
        for(unsigned i=0;i<count_;++i){auto& e=entries_[i];if(!SamePath(e.path,s.path))continue;
            if(s.revision<e.revision)return Result::Stale;
            if(s.revision==e.revision)return s.open==e.open&&s.locked==e.locked?Result::Duplicate:Result::Conflict;
            e.revision=s.revision;e.open=s.open;e.locked=s.locked;return Result::Accepted;
        }
        if(count_==entries_.size())return Result::Full;
        entries_[count_++]={s.path,s.revision,s.open,s.locked};return Result::Accepted;
    }
};
}
