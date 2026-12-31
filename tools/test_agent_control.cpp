#include "game/agent_control_model.h"
#include <cassert>
#include <limits>
using namespace aimp::agent_control;
int main(){
    for(const auto& entry:aimp::pickup_catalog::Entries()){
        std::ostringstream command;command<<"pickup-collect:"<<std::hex<<std::uppercase;
        for(unsigned i=0;i<entry.path.count;++i){if(i)command<<':';command.width(8);command.fill('0');command<<entry.path.ids[i];}
        aimp::entity_path::Path path;assert(PickupSourcePath(command.str(),path)&&path.count==entry.path.count&&path.ids==entry.path.ids);
        Request exact;assert(Parse("session id 5000 7 "+command.str(),exact));
        assert(CoordinatedCommandAllowed(command.str(),true,false));
        assert(!CoordinatedCommandAllowed(command.str(),false,false)&&!CoordinatedCommandAllowed(command.str(),false,true));
        assert(!PickupSourcePath(command.str()+":",path));
        auto unknown=command.str();unknown.back()=unknown.back()=='0'?'1':'0';assert(!PickupSourcePath(unknown,path));
    }
    aimp::entity_path::Path invalidPath;
    for(const char* invalid:{"pickup-collect:","pickup-collect:4AF05BFE/2A690B1C", "pickup-collect:4AF05BF:2A690B1C",
        "pickup-collect:4AF05BFG:2A690B1C", "pickup-collect:00000000"})assert(!PickupSourcePath(invalid,invalidPath));
    Request oversized;assert(!Parse("session id 5000 7 "+std::string(80,'x'),oversized));
    for(const char* command:{"door-open-checkpoint","door-close-checkpoint","npc-source-despawn-front-desk"}) {
        assert(CoordinatedCommandAllowed(command,true,false));
        assert(!CoordinatedCommandAllowed(command,false,false));
        assert(!CoordinatedCommandAllowed(command,false,true));
    }
    for(const char* command:{"door-cancel","door-open-nearest","spawn-alien","load-current"})
        assert(!CoordinatedCommandAllowed(command,true,false));
    assert(CoordinatedCommandAllowed("multiplayer-record-stop",true,false));
    assert(CoordinatedCommandAllowed("multiplayer-replay-start",false,true));
    assert(!CoordinatedCommandAllowed("multiplayer-replay-start",true,false));
    Request r{};
    uint32_t npcId=0;
    int yaw=0,distance=0;
    assert(NpcStepArguments("npc-step:-418:400",yaw,distance) && yaw==-418 && distance==400);
    assert(NpcStepArguments("npc-step:0:800",yaw,distance) && yaw==0 && distance==800);
    for(const char* invalid:{"npc-step:3142:400","npc-step:-3142:400","npc-step:0:99","npc-step:0:801","npc-step:0:0400","npc-step:-0:400","npc-step:1.2:400","npc-step:0:400:1","npc-step:--1:400","npc-step:999999999:400"})assert(!NpcStepArguments(invalid,yaw,distance));
    assert(NpcTargetId("npc-test-id:6",npcId)&&npcId==6);
    assert(NpcTargetId("npc-test-id:4294967295",npcId)&&npcId==0xffffffffu);
    for(const char* invalid:{"npc-test-id:","npc-test-id:0","npc-test-id:06","npc-test-id:-1","npc-test-id:1x","npc-test-id:4294967296","npc-test-id:11111111111"})assert(!NpcTargetId(invalid,npcId));
    assert(Parse("session id 5000 7 npc-test-id:6",r));
    assert(Parse("session-1 id_2 5000 7 spawn-joe\n",r));
    assert(Valid(r,"session-1",7,1000));
    assert(!Valid(r,"previous",7,1000));
    assert(!Valid(r,"session-1",8,1000));
    assert(!Valid(r,"session-1",7,5001));
    assert(!Valid(r,"session-1",7,static_cast<uint64_t>(-1)));
    assert(!Parse("s id 5000 7 heal extra",r));
    assert(!Parse("s id 5000 7 heal\"",r));
    assert(!Parse("s id nope 7 heal",r));
    // Coordinates in commands (save_terminal/lift_ride
    // commands were dropped as unparseable), but never in the session or id.
    assert(Parse("s id 5000 7 twin-face:-22.390,13.350,-43.170",r)&&r.command=="twin-face:-22.390,13.350,-43.170");
    assert(Parse("s id 5000 7 twin-teleport:-5.800,12.650,10.400",r));
    assert(!Parse("s.1 id 5000 7 heal",r));
    assert(!Parse("s id,2 5000 7 heal",r));
    assert(!Parse("s id 5000 7 twin-face:1;2",r));
    uint16_t target=0;
    assert(HealthTarget(50,100,1.5f,target)&&target==150);
    assert(!HealthTarget(0,100,1,target)); // Never revive dead actors.
    assert(!HealthTarget(1,65535,2,target));
    assert(!HealthTarget(1,100,std::numeric_limits<float>::quiet_NaN(),target));
    assert(!HealthTarget(1,100,-1,target));
}
