#include "game/peer_puppet_policy.h"
#include "game/game_state.h"
#include <limits>
#include <cstdio>
#include <cmath>
#define CHECK(x) do{if(!(x)){std::printf("FAIL line %d: %s\n",__LINE__,#x);return 1;}}while(0)
int main(){
    using namespace aimp;
    const float nan=std::numeric_limits<float>::quiet_NaN();
    CHECK(!ValidNetworkPose(nan,0,0,0,0));CHECK(!ValidNetworkPose(0,0,0,100,0));
    CHECK(!ValidNetworkPose(100001,0,0,0,0));CHECK(ValidNetworkPose(10,2,3,3.14f,1));
    CHECK(NewerPoseTick(0,0xFFFFFFFF));CHECK(!NewerPoseTick(4,4));CHECK(!NewerPoseTick(3,4));
    PeerPuppetPolicy p;float x=0,z=0;
    CHECK(p.Arm(100,200,10,20,1));
    CHECK(p.Step(101,200,1.05,1.05,10,20,x,z));CHECK(std::fabs(x-10.2f)<0.001f && z==20);
    CHECK(!p.Step(101,200,1,2,10,20,x,z));CHECK(!p.active);
    CHECK(p.Arm(100,200,10,20,1));CHECK(!p.Step(109,200,1.1,1.1,10,20,x,z));
    CHECK(p.Arm(100,200,10,20,1));CHECK(!p.Step(101,200,1.1,1.1,20,20,x,z));
    CHECK(p.Arm(100,200,10,20,1));CHECK(!p.Step(nan,200,1.1,1.1,10,20,x,z));
    CHECK(p.Arm(100,200,10,20,1));CHECK(!p.Step(100,200,2,1,10,20,x,z));
    CHECK(p.Arm(100,200,10,20,1));CHECK(!p.Step(100,200,0.5,0.5,10,20,x,z));
    CHECK(!p.Arm(nan,0,0,0,1));
    auto& state=GameState::Get();PlayerPose pose;
    state.UpsertRemote(100,"peer",pose,1,false);CHECK(!state.Remotes()[0].hasPose);
    pose.tick=10;pose.position.x=5;state.UpsertRemote(100,nullptr,pose,2);
    state.UpsertRemote(100,"renamed",PlayerPose{},3,false);
    CHECK(state.Remotes()[0].pose.position.x==5 && state.Remotes()[0].recvTime==2);
    pose.tick=9;pose.position.x=2;state.UpsertRemote(100,nullptr,pose,3);CHECK(state.Remotes()[0].pose.position.x==5);
    pose.tick=11;pose.position.x=nan;state.UpsertRemote(100,nullptr,pose,3);CHECK(state.Remotes()[0].recvTime==2);
    pose.position.x=6;state.UpsertRemote(100,nullptr,pose,3);CHECK(state.Remotes()[0].pose.position.x==6);
    state.RemoveRemote(100);
    pose.tick=0xFFFFFFFF;state.UpsertRemote(100,nullptr,pose,4);pose.tick=0;pose.position.x=7;
    state.UpsertRemote(100,nullptr,pose,5);CHECK(state.Remotes()[0].pose.position.x==7);
    state.RemoveRemote(100);
    pose.yaw=100;pose.tick=0;state.UpsertSynthetic(1,"ghost",pose,1);pose.position.x=8;
    state.UpsertSynthetic(1,"ghost",pose,2);CHECK(state.Remotes()[0].pose.position.x==8);
    state.RemoveSynthetic(1);
    puts("peer puppet: bounded movement, stale/discontinuous input, invalid poses, sequence wrap/reorder, Hello and synthetic regressions PASS");
}
