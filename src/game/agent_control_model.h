#pragma once
#include <cmath>
#include <cstdint>
#include <string>
#include <sstream>
#include "game/pickup_catalog.h"

namespace aimp::agent_control {
struct Request { std::string session,id,command; uint64_t expires=0; uint32_t generation=0; };
inline bool CheckpointDoorCommand(const std::string& command) {
    return command=="door-open-checkpoint"||command=="door-close-checkpoint";
}
inline bool PickupSourcePath(const std::string& command,entity_path::Path& path) {
    path={};const std::string prefix="pickup-collect:";
    if(command.rfind(prefix,0)!=0||command.size()>prefix.size()+7*9-1)return false;
    size_t at=prefix.size();while(at<command.size()){
        if(path.count==7||command.size()-at<8)return false;uint32_t id=0;
        for(unsigned i=0;i<8;++i){const char c=command[at++];unsigned digit;
            if(c>='0'&&c<='9')digit=unsigned(c-'0');else if(c>='A'&&c<='F')digit=unsigned(c-'A'+10);
            else if(c>='a'&&c<='f')digit=unsigned(c-'a'+10);else return false;id=(id<<4)|digit;}
        path.ids[path.count++]=id;if(at==command.size())break;
        if(command[at++]!=':'||at==command.size())return false;
    }
    return pickup_catalog::Index(path)>=0;
}
inline bool RecordedWorldCommand(const std::string& command) {
    entity_path::Path path;return CheckpointDoorCommand(command)||PickupSourcePath(command,path)||command=="npc-source-despawn-front-desk";
}
inline bool CoordinatedCommandAllowed(const std::string& command,bool recording,bool loadReady) {
    if(command=="multiplayer-record-stop"||command=="multiplayer-replay-stop"||command=="multiplayer-stop")return true;
    if(loadReady&&(command=="multiplayer-replay-start"||command=="multiplayer-replay-faults"))return true;
    // These existing authored operations provide actual world-change source
    // coverage. No other local mutation can enter coordinated replay/loading.
    return recording&&RecordedWorldCommand(command);
}
inline bool NpcStepArguments(const std::string& command,int& yawMilli,int& distanceMilli) {
    const std::string prefix="npc-step:";
    if(command.rfind(prefix,0)!=0)return false;
    const auto split=command.find(':',prefix.size());
    if(split==std::string::npos)return false;
    const auto integer=[](const std::string& text,bool signedValue,int& value){
        if(text.empty() || text.size()>5)return false;
        size_t start=(signedValue&&text[0]=='-')?1:0;
        if(start==text.size() || (text[start]=='0' && text.size()-start>1))return false;
        int n=0;for(size_t i=start;i<text.size();++i){if(text[i]<'0'||text[i]>'9')return false;n=n*10+text[i]-'0';}
        if(start && n==0)return false;
        value=start?-n:n;return true;
    };
    int yaw=0,distance=0;
    if(!integer(command.substr(prefix.size(),split-prefix.size()),true,yaw) ||
       !integer(command.substr(split+1),false,distance) || yaw < -3141 || yaw > 3141 || distance<100 || distance>800)return false;
    yawMilli=yaw;distanceMilli=distance;return true;
}
inline bool NpcTargetId(const std::string& command,uint32_t& id) {
    const std::string prefix="npc-test-id:";
    if(command.rfind(prefix,0)!=0)return false;
    const auto digits=command.substr(prefix.size());
    if(digits.empty() || digits.size()>10 || digits[0]=='0')return false;
    uint64_t value=0;
    for(char c:digits){if(c<'0'||c>'9')return false;value=value*10+(c-'0');if(value>0xffffffffu)return false;}
    id=static_cast<uint32_t>(value);return true;
}
inline bool Parse(const std::string& line, Request& request) {
    std::istringstream input(line);std::string extra;
    if(!(input>>request.session>>request.id>>request.expires>>request.generation>>request.command) || input>>extra)return false;
    const auto safe=[](const std::string& text,const char* extra) {
        if(text.empty()||text.size()>64)return false;
        return text.find_first_not_of(std::string("0123456789abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ_:-")+extra)==std::string::npos;
    };
    // Commands may carry coordinates (twin-face:-22.390,13.350,-43.170 and
    // twin-teleport:x,y,z): '.' and ',' are allowed there only; the session and
    // request id stay word characters.
    entity_path::Path pickup;
    return safe(request.session,"")&&safe(request.id,"")&&(safe(request.command,".,")||PickupSourcePath(request.command,pickup));
}
inline bool Valid(const Request& r,const std::string& session,uint32_t generation,uint64_t now) {
    return r.session==session && r.generation==generation && r.expires>=now && r.expires-now<=10000;
}
inline bool HealthTarget(uint16_t current,uint16_t baseMaximum,float scale,uint16_t& target) {
    const float maximum=baseMaximum*scale;
    if(!current || !std::isfinite(scale)||scale<=0 || !std::isfinite(maximum)||maximum<1||maximum>=65536)return false;
    target=static_cast<uint16_t>(maximum);return true;
}
}
