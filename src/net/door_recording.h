#pragma once
#include "net/door_wire.h"
#include "game/door_catalog.h"
#include "game/tech_comms_scope.h"
#include "game/door_operation.h"
#include <vector>
#include <istream>
#include <utility>
namespace aimp::door_recording {
constexpr uint32_t Magic=0x31524444,Seal=0xC105ED01,LimitMs=120000;
constexpr unsigned HeaderBytes=80,PrefixBytes=16,MaxRows=30000;
struct Row {uint32_t at=0,flags=0;bool baseline=false;door_wire::State state;};
struct Source {uint32_t process=0,generation=0,start=0,duration=0;unsigned baseline=0,paths=0;std::vector<Row> rows;};
inline bool Settled(uint32_t flags){return !(flags&0x30000)&&((flags&0x60)==0x20||(flags&0x60)==0x40);}
inline void Header(uint8_t (&out)[HeaderBytes],const Source& s,bool sealed){
    for(auto& b:out)b=0;door_wire::Put(out,Magic,4);out[4]=2;
    door_wire::Put(out+8,s.process,4);door_wire::Put(out+12,s.generation,4);door_wire::Put(out+16,s.start,4);
    door_wire::Put(out+20,sealed?Seal:0,4);door_wire::Put(out+24,s.duration,4);door_wire::Put(out+28,s.rows.size(),4);
    door_wire::Put(out+32,s.baseline,4);door_wire::Put(out+36,s.paths,4);
    for(unsigned i=0;i<32;++i)out[40+i]=level_scope::ActiveCanonical()[i];
}
// Fully validate before any one-shot native player construction. Pointer-free
// captured wire states remain immutable; refreshes retain their revision.
inline bool Read(std::istream& in,uint32_t process,uint32_t generation,Source& out){
    out={};uint8_t h[HeaderBytes]{};if(!in.read(reinterpret_cast<char*>(h),sizeof(h)))return false;
    if(door_wire::Get(h,4)!=Magic||(h[4]!=1&&h[4]!=2)||door_wire::Get(h+5,3)||door_wire::Get(h+20,4)!=Seal||door_wire::Get(h+72,8))return false;
    Source s;s.process=uint32_t(door_wire::Get(h+8,4));s.generation=uint32_t(door_wire::Get(h+12,4));s.start=uint32_t(door_wire::Get(h+16,4));
    s.duration=uint32_t(door_wire::Get(h+24,4));const auto count=unsigned(door_wire::Get(h+28,4));
    s.baseline=unsigned(door_wire::Get(h+32,4));s.paths=unsigned(door_wire::Get(h+36,4));
    if(s.process!=process||!s.generation||(s.generation!=generation&&(s.generation==UINT32_MAX||s.generation+1!=generation))||
       !s.duration||s.duration>LimitMs||!count||count>MaxRows||!s.baseline||s.baseline>s.paths||s.paths>door_catalog::Count()||count<s.paths*2)return false;
    for(unsigned i=0;i<32;++i)if(h[40+i]!=level_scope::ActiveCanonical()[i])return false;
    door_wire::State latest[door_catalog::Capacity]{};uint32_t lastAt[door_catalog::Capacity]{};bool lastSettled[door_catalog::Capacity]{};door_wire::Epoch epoch;
    uint32_t previous=0;uint64_t revision=0;unsigned paths=0,baselines=0;
    for(unsigned n=0;n<count;++n){uint8_t p[PrefixBytes]{},bytes[door_wire::MaxBytes]{};
        if(!in.read(reinterpret_cast<char*>(p),sizeof(p))||p[10]>1||door_wire::Get(p+11,5))return false;
        Row row;row.at=uint32_t(door_wire::Get(p,4));row.flags=uint32_t(door_wire::Get(p+4,4));row.baseline=p[10]!=0;
        const auto size=unsigned(door_wire::Get(p+8,2));if(size<door_wire::HeaderBytes||size>sizeof(bytes)||row.at<previous||row.at>s.duration||
            !in.read(reinterpret_cast<char*>(bytes),size)||!door_wire::Decode(bytes,size,row.state))return false;
        bool open=false,locked=false;const bool settled=Settled(row.flags);
        const auto index=door_catalog::Index(row.state.path);if(index<0||!DoorDesiredState(row.flags,open,locked)||
            ((!settled)&&(h[4]==1||row.baseline))||row.state.open!=open||row.state.locked!=locked||
            row.state.epoch.load!=s.generation||row.state.epoch.manifest!=level_scope::ActiveCanonical())return false;
        if(n==0)epoch=row.state.epoch;else if(!(row.state.epoch==epoch))return false;
        auto& old=latest[index];if(!old.revision){++paths;if(row.state.revision<=revision)return false;}
        else if(row.state.revision<old.revision||(row.state.revision==old.revision&&(row.state.open!=old.open||row.state.locked!=old.locked)))return false;
        if(row.state.revision!=old.revision){if(row.state.revision<=revision)return false;revision=row.state.revision;}
        if(row.baseline){if(n!=baselines||old.revision||row.at>250)return false;++baselines;}
        old=row.state;lastAt[index]=row.at;lastSettled[index]=settled;previous=row.at;s.rows.push_back(row);
    }
    if(in.peek()!=std::char_traits<char>::eof()||in.bad()||paths!=s.paths||baselines!=s.baseline)return false;
    // Stop seals only a fresh settled observation of every recorded path.
    for(unsigned i=0;i<door_catalog::Count();++i)if(latest[i].revision&&(!lastSettled[i]||s.duration-lastAt[i]>250))return false;
    out=std::move(s);return true;
}
}
