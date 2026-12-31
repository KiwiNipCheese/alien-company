#include "net/npc_pose_wire.h"
#include "net/npc_position_replay.h"
#include <cassert>
#include <memory>
#include <sstream>
#include <vector>
#include <cstdio>
using namespace aimp;
namespace {
// One root bone and a two-bone chain: enough for envelope checks.
std::unique_ptr<pose_codec::Rig> SmallRig(){
    auto r=std::make_unique<pose_codec::Rig>();r->count=3;
    for(unsigned i=0;i<3;++i){r->hashes[i]=i+1;r->parents[i]=int16_t(i)-1;r->reference[i].t[1]=i?.25f:0.f;}
    assert(pose_codec::Prepare(*r));return r;
}
bones::Trs scratch[bones::MaxBones];
}
int main(){
    npc_position::State state;state.epoch={11,22,3,4};state.incarnation=12;state.sequence=8;
    state.path.count=6;state.path.ids={0x4AF05BFE,0x7560F209,0x6B437243,0xCBB09D48,0x1571CE30,0xB360341C};
    state.health=6400;state.sampleTimeMs=1000;
    auto rig=SmallRig();
    auto frame=std::make_unique<npc_snapshot::Frame>();frame->binding=npc_pose_wire::Binding(state,rig->key);frame->hostTick=state.sampleTimeMs;
    frame->maxHealth=6400;frame->presentation.health=6400;frame->presentation.bones.sequence=state.sequence;
    frame->presentation.bones.count=3;for(unsigned i=0;i<3;++i){frame->presentation.bones.hash[i]=i+1;
        frame->presentation.bones.model[i].t[1]=.25f*float(i);}
    assert(frame->binding.templateKey==npc_pose_wire::AndroidTemplate&&frame->binding.object==npc_pose_wire::PathKey(state.path));
    std::vector<uint8_t> packet(npc_pose_wire::MaxPacket);
    const auto n=npc_pose_wire::Encode(state.epoch,*frame,*rig,50,scratch,packet.data(),packet.size());
    assert(n&&n<=1200&&npc_position::Get(packet.data(),4)==npc_pose_wire::Magic);
    // One self-contained datagram: the fixed header names the whole identity.
    npc_pose_wire::Header h;assert(npc_pose_wire::Peek(packet.data(),n,h));
    assert(h.epochTag==npc_pose_wire::EpochTag(state.epoch)&&h.object==npc_pose_wire::PathKey(state.path)&&h.rig==rig->key&&
           h.incarnation==12&&h.sequence==8&&h.hostTick==1000&&h.templateKey==2&&h.count==3&&h.periodMs==50&&h.level==0);
    auto decoded=std::make_unique<npc_snapshot::Frame>();
    assert(npc_pose_wire::Decode(state.epoch,*rig,packet.data(),n,*decoded,h)&&decoded->binding==frame->binding);
    // The tag covers both endpoint epochs and both load generations: a client
    // reload or another host session never matches an old pose.
    const auto tag=npc_pose_wire::EpochTag(state.epoch);
    for(int field=0;field<4;++field){auto e=state.epoch;
        if(field==0)e.hostNonce^=1;else if(field==1)e.clientNonce^=1;else if(field==2)++e.hostGeneration;else ++e.clientGeneration;
        assert(npc_pose_wire::EpochTag(e)!=tag&&!npc_pose_wire::Decode(e,*rig,packet.data(),n,*decoded,h));}
    // The encoder refuses a frame of another epoch (session/load mismatch).
    auto epoch=state.epoch;++epoch.hostGeneration;assert(!npc_pose_wire::Encode(epoch,*frame,*rig,50,scratch,packet.data(),packet.size()));
    epoch=state.epoch;++epoch.clientGeneration; // client side differs, host side matches: encodes, but under another tag
    std::vector<uint8_t> other(npc_pose_wire::MaxPacket);
    const auto m=npc_pose_wire::Encode(epoch,*frame,*rig,50,scratch,other.data(),other.size());
    assert(m==n&&npc_pose_wire::Peek(other.data(),m,h)&&h.epochTag!=tag&&!npc_pose_wire::Decode(state.epoch,*rig,other.data(),m,*decoded,h));
    auto path=state.path;path.ids[1]^=1;assert(npc_pose_wire::PathKey(path)!=npc_pose_wire::PathKey(state.path));
    // Header refusals: magic, version, reserved flag bits, species, period.
    for(auto [offset,value]:std::initializer_list<std::pair<unsigned,uint8_t>>{{0,0},{4,2},{5,0x40},{5,0x80},{6,0},{6,10},{7,0},{7,101}}){
        auto p=packet;p[offset]=value;assert(!npc_pose_wire::Peek(p.data(),n,h));}
    assert(!npc_pose_wire::Peek(packet.data(),npc_pose_wire::HeaderBytes-1,h)&&!npc_pose_wire::Peek(packet.data(),1201,h));
    // The local recording keeps the npc_snapshot file format (not the wire).
    std::ostringstream file(std::ios::binary);assert(npc_replay::WriteHeader(file));
    uint8_t movement[npc_position::MaxBytes];const auto size=npc_position::Encode(false,state,movement,sizeof(movement));
    assert(npc_replay::Write(file,50,movement,unsigned(size),frame.get()));
    std::istringstream input(file.str(),std::ios::binary);std::vector<npc_replay::Record> records;std::string error;
    assert(npc_replay::Read(input,records,error)&&records.size()==1&&!records[0].pose.empty());
    assert(npc_snapshot::Decode(records[0].pose.data(),records[0].pose.size(),*decoded)&&decoded->binding==frame->binding);
    ++frame->binding.incarnation;assert(!npc_replay::Write(file,100,movement,unsigned(size),frame.get()));
    std::puts("NPC pose envelope (ANP2) and recording: whole-epoch tag, full roster key, rig key, header refusals and paired movement/pose identity checks passed");
}
