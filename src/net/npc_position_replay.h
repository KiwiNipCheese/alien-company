#pragma once
#include "net/npc_position_wire.h"
#include "net/npc_pose_wire.h"
#include "net/npc_paired_wire.h"
#include "net/npc_lifecycle_wire.h"
#include <vector>
#include <fstream>
#include <string>
#include <cstring>

namespace aimp::npc_replay {
// Local test artifact. It stores canonical production packets, not pointers or
// commands. Epochs are remapped only by the explicitly armed local replay owner.
constexpr uint32_t Magic=0x3152504e,LimitMs=120000,MaxRecords=24000;
constexpr uint64_t MaxFileBytes=128ULL*1024*1024;
struct Record {uint32_t at=0;std::vector<uint8_t> bytes,pose,pair,lifecycle;};
inline bool WriteHeader(std::ostream& out,uint32_t sourceStartMs=0,uint32_t sourcePid=0){uint8_t b[16]{};npc_position::Put(b,Magic,4);b[4]=4;
    npc_position::Put(b+8,sourceStartMs,4);npc_position::Put(b+12,sourcePid,4);out.write(reinterpret_cast<char*>(b),16);return bool(out);}
inline bool Write(std::ostream& out,uint32_t at,const uint8_t* data,unsigned n,const npc_snapshot::Frame* pose=nullptr,const npc_paired::Packet* pair=nullptr,const npc_lifecycle::Packet* lifecycle=nullptr){
    npc_position::State state;if(at>LimitMs||!npc_position::Decode(false,data,n,state))return false;
    uint8_t encoded[npc_snapshot::MaxBytes];const auto poseBytes=pose?npc_snapshot::Encode(*pose,encoded,sizeof(encoded)):0;
    if(pose&&(!poseBytes||pose->binding!=npc_pose_wire::Binding(state,pose->binding.rigKey)||pose->presentation.bones.sequence!=state.sequence))return false;
    uint8_t paired[npc_paired::MaxBytes];const auto pairBytes=pair?npc_paired::Encode(*pair,paired,sizeof(paired)):0;
    if(pair&&(!pairBytes||pair->kind!=npc_paired::Kind::State||!(pair->epoch==state.epoch)||pair->event.incarnation!=state.incarnation||
       !npc_position::SamePath(pair->event.path,state.path)))return false;
    uint8_t life[npc_lifecycle::MaxBytes];const auto lifeBytes=lifecycle?npc_lifecycle::Encode(*lifecycle,life,sizeof(life)):0;
    if(lifecycle&&(!lifeBytes||pose||pair||lifecycle->kind!=npc_lifecycle::Kind::Despawn||lifecycle->epoch!=state.epoch||
       lifecycle->event.incarnation!=state.incarnation||!npc_position::SamePath(lifecycle->event.path,state.path)))return false;
    const auto offset=out.tellp();if(offset<0||uint64_t(offset)+20+n+poseBytes+pairBytes+lifeBytes>MaxFileBytes)return false;
    uint8_t b[20];npc_position::Put(b,at,4);npc_position::Put(b+4,n,4);npc_position::Put(b+8,poseBytes,4);npc_position::Put(b+12,pairBytes,4);npc_position::Put(b+16,lifeBytes,4);
    out.write(reinterpret_cast<char*>(b),20);out.write(reinterpret_cast<const char*>(data),n);
    if(poseBytes)out.write(reinterpret_cast<const char*>(encoded),poseBytes);
    if(pairBytes)out.write(reinterpret_cast<const char*>(paired),pairBytes);
    if(lifeBytes)out.write(reinterpret_cast<const char*>(life),lifeBytes);return bool(out);
}
inline bool Read(std::istream& in,std::vector<Record>& records,std::string& error,uint32_t* sourceStartMs=nullptr,uint32_t* sourcePid=nullptr){
    records.clear();error.clear();uint8_t b[20]{};
    if(!in.read(reinterpret_cast<char*>(b),16)||npc_position::Get(b,4)!=Magic||(b[4]!=2&&b[4]!=3&&b[4]!=4)){error="recording_header";return false;}
    const unsigned version=b[4];uint64_t total=16;
    for(unsigned i=5;i<(version>=3?8u:16u);++i)if(b[i]){error="recording_version";return false;}
    if(sourceStartMs)*sourceStartMs=version>=3?uint32_t(npc_position::Get(b+8,4)):0;
    if(sourcePid)*sourcePid=version>=3?uint32_t(npc_position::Get(b+12,4)):0;
    uint32_t previous=0;
    while(in.peek()!=std::char_traits<char>::eof()){
        const unsigned prefix=version==4?20:version==3?16:8;
        if(records.size()==MaxRecords||!in.read(reinterpret_cast<char*>(b),prefix)){error="recording_truncated_or_capacity";return false;}
        Record r;r.at=uint32_t(npc_position::Get(b,4));const auto n=uint32_t(npc_position::Get(b+4,4));
        const auto poseBytes=version>=3?uint32_t(npc_position::Get(b+8,4)):0,pairBytes=version>=3?uint32_t(npc_position::Get(b+12,4)):0;
        const auto lifeBytes=version==4?uint32_t(npc_position::Get(b+16,4)):0;
        total+=prefix+uint64_t(n)+poseBytes+pairBytes+lifeBytes;
        if(r.at<previous||r.at>LimitMs||n<npc_position::HeaderBytes||n>npc_position::MaxBytes||poseBytes>npc_snapshot::MaxBytes||
           pairBytes>npc_paired::MaxBytes||lifeBytes>npc_lifecycle::MaxBytes||total>MaxFileBytes){error="recording_bounds";return false;}
        r.bytes.resize(n);npc_position::State s;
        if(!in.read(reinterpret_cast<char*>(r.bytes.data()),n)||!npc_position::Decode(false,r.bytes.data(),n,s)){error="recording_invalid_packet";return false;}
        if(poseBytes){r.pose.resize(poseBytes);npc_snapshot::Frame frame;
            if(!in.read(reinterpret_cast<char*>(r.pose.data()),poseBytes)||!npc_snapshot::Decode(r.pose.data(),poseBytes,frame)||
               frame.binding!=npc_pose_wire::Binding(s,frame.binding.rigKey)||frame.presentation.bones.sequence!=s.sequence){error="recording_invalid_pose";return false;}}
        if(pairBytes){r.pair.resize(pairBytes);npc_paired::Packet pair;
            if(!in.read(reinterpret_cast<char*>(r.pair.data()),pairBytes)||!npc_paired::Decode(r.pair.data(),pairBytes,pair)||
               pair.kind!=npc_paired::Kind::State||!(pair.epoch==s.epoch)||pair.event.incarnation!=s.incarnation||
               !npc_position::SamePath(pair.event.path,s.path)){error="recording_invalid_pair";return false;}}
        if(lifeBytes){r.lifecycle.resize(lifeBytes);npc_lifecycle::Packet life;
            if(poseBytes||pairBytes||!in.read(reinterpret_cast<char*>(r.lifecycle.data()),lifeBytes)||
               !npc_lifecycle::Decode(r.lifecycle.data(),lifeBytes,life)||life.kind!=npc_lifecycle::Kind::Despawn||life.epoch!=s.epoch||
               life.event.incarnation!=s.incarnation||!npc_position::SamePath(life.event.path,s.path)){
                error="recording_invalid_lifecycle";return false;}}
        previous=r.at;records.push_back(std::move(r));
    }
    if(in.bad()||records.empty()){error="recording_empty_or_io";return false;}return true;
}
}
