#pragma once
#include "net/player_wire.h"
#include <vector>
#include <istream>
#include <ostream>
namespace aimp::player_replay {
constexpr uint32_t Magic=0x31525050,LimitMs=120000,MaxRecords=24000;
struct Record{uint32_t at=0;player_wire::Packet packet;};
inline bool Header(std::ostream& out){uint8_t b[8]{};player_wire::Put(b,Magic,4);b[4]=4;out.write(reinterpret_cast<char*>(b),8);return bool(out);}
inline bool Recorded(player_wire::Kind k){return k==player_wire::Kind::State||k==player_wire::Kind::Transition||k==player_wire::Kind::Equipment||k==player_wire::Kind::Health||k==player_wire::Kind::Medical;}
inline bool Write(std::ostream& out,uint32_t at,const player_wire::Packet& p){
    uint8_t b[8+player_wire::MaxBytes]{};player_wire::Put(b,at,4);
    const auto size=player_wire::Encode(p,b+8,player_wire::MaxBytes);
    if(at>LimitMs||!Recorded(p.kind)||!size||p.terminalHealth)return false;
    player_wire::Put(b+4,size,2);out.write(reinterpret_cast<char*>(b),8+size);return bool(out);
}
inline bool Read(std::istream& in,std::vector<Record>& rows){
    rows.clear();uint8_t header[8];if(!in.read(reinterpret_cast<char*>(header),8)||player_wire::Get(header,4)!=Magic||header[4]!=4||header[5]||header[6]||header[7])return false;
    uint32_t previous=0,sequence=0,transition=0,eventSequence=0,equipment=0,medical=0,health[2]{};player_wire::Epoch source{};bool stateSeen=false;
    while(in.peek()!=std::char_traits<char>::eof()){
        uint8_t prefix[8],b[player_wire::MaxBytes];Record r;
        if(rows.size()==MaxRecords||!in.read(reinterpret_cast<char*>(prefix),sizeof(prefix)))return false;
        const auto size=unsigned(player_wire::Get(prefix+4,2));
        if(size>sizeof(b)||size<player_wire::HeaderBytes||prefix[6]||prefix[7]||!in.read(reinterpret_cast<char*>(b),size))return false;
        r.at=uint32_t(player_wire::Get(prefix,4));
        if(r.at>LimitMs||r.at<previous||!player_wire::Decode(b,size,r.packet)||!Recorded(r.packet.kind)||r.packet.terminalHealth)return false;
        auto& p=r.packet;if(source.Valid()&&!(p.source==source))return false;
        if(p.kind==player_wire::Kind::State){
            if((sequence&&int32_t(p.input.sequence-sequence)<=0)||p.revision>transition||p.equipmentRevision>equipment)return false;
            sequence=p.input.sequence;stateSeen=true;
        }else if(p.kind==player_wire::Kind::Transition){
            if(p.revision!=transition+1||(eventSequence&&int32_t(p.input.sequence-eventSequence)<=0)||p.equipmentRevision>equipment)return false;
            transition=p.revision;eventSequence=p.input.sequence;
        }else if(p.kind==player_wire::Kind::Equipment){if(p.revision<=equipment||p.equipment.afterTransitionRevision>transition||p.equipment.afterMedicalRevision>medical)return false;equipment=p.revision;}
        else if(p.kind==player_wire::Kind::Medical){if(p.revision!=medical+1||p.medical.equipmentRevision>equipment||p.medical.afterTransitionRevision>transition)return false;medical=p.revision;}
        else{if(p.revision!=health[p.healthLane]+1)return false;health[p.healthLane]=p.revision;}
        source=p.source;previous=r.at;rows.push_back(r);
    }
    return !in.bad()&&stateSeen&&equipment!=0;
}
}
