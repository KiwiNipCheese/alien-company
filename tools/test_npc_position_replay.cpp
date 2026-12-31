#include "net/npc_position_replay.h"
#include <cassert>
#include <sstream>
#include <cstdio>
using namespace aimp;
namespace {
constexpr size_t FileHeader=16,Prefix=20;
constexpr uint32_t SourceStart=0xFFFFFFC0u,SourcePid=42;
npc_position::State State(){
    npc_position::State s;s.epoch={1,2,3,4};s.incarnation=3;s.sequence=7;s.health=6400;s.sampleTimeMs=SourceStart;
    s.path={6,{0x4AF05BFE,0x7560F209,0x6B437243,0x096D32DA,0x1571CE30,0xB360341C}};return s;
}
std::vector<uint8_t> Movement(const npc_position::State& s){
    std::vector<uint8_t> bytes(npc_position::MaxBytes);const auto n=npc_position::Encode(false,s,bytes.data(),bytes.size());assert(n);bytes.resize(n);return bytes;
}
npc_snapshot::Frame Pose(const npc_position::State& s){
    npc_snapshot::Frame f;f.binding=npc_pose_wire::Binding(s,999);f.hostTick=s.sampleTimeMs;f.maxHealth=f.presentation.health=6400;
    f.presentation.bones.sequence=s.sequence;f.presentation.bones.count=69;
    for(unsigned i=0;i<69;++i)f.presentation.bones.hash[i]=i+1;return f;
}
npc_paired::Packet Pair(const npc_position::State& s){
    npc_paired::Packet p;p.epoch=s.epoch;p.event.path=s.path;p.event.incarnation=s.incarnation;
    p.event.eventSequence=1;p.event.actionRevision=11;p.event.sampleTimeMs=s.sampleTimeMs;
    p.event.descriptorIndex=24;p.event.descriptorKey=17;p.event.kindMask=8;p.event.victim=npc_paired::Victim::ClientPlayer;return p;
}
npc_lifecycle::Packet Life(const npc_position::State& s){
    npc_lifecycle::Packet p;p.epoch=s.epoch;p.event.path=s.path;p.event.incarnation=s.incarnation;p.event.revision=19;p.event.sourceMs=s.sampleTimeMs;return p;
}
bool Load(const std::string& bytes,std::vector<npc_replay::Record>* output=nullptr,const char* expectedError=nullptr){
    std::istringstream in(bytes,std::ios::binary);std::vector<npc_replay::Record> rows;std::string error;
    const bool result=npc_replay::Read(in,rows,error);if(expectedError)assert(error==expectedError);if(output)*output=std::move(rows);return result;
}
void Put(std::string& bytes,size_t offset,uint64_t value,unsigned count=4){
    assert(offset+count<=bytes.size());npc_position::Put(reinterpret_cast<uint8_t*>(bytes.data())+offset,value,count);
}
std::string Good(){
    auto s=State();std::ostringstream out(std::ios::binary);assert(npc_replay::WriteHeader(out,SourceStart,SourcePid));
    for(unsigned i=0;i<3;++i){s.sequence=7+i;s.sampleTimeMs=SourceStart+i*100;s.root[0]=s.physics[0]=float(i);const auto bytes=Movement(s);
        assert(npc_replay::Write(out,i*100,bytes.data(),unsigned(bytes.size())));}
    return out.str();
}
std::string LifecycleFile(){
    auto s=State();std::ostringstream out(std::ios::binary);assert(npc_replay::WriteHeader(out,SourceStart,SourcePid));
    auto bytes=Movement(s);assert(npc_replay::Write(out,0,bytes.data(),unsigned(bytes.size())));
    ++s.sequence;s.sampleTimeMs=0;bytes=Movement(s);const auto life=Life(s);
    assert(npc_replay::Write(out,64,bytes.data(),unsigned(bytes.size()),nullptr,nullptr,&life));return out.str();
}
void Framing(){
    const auto good=Good();assert(uint8_t(good[4])==4&&Load(good));
    const size_t stride=Prefix+Movement(State()).size();assert(good.size()==FileHeader+3*stride);
    // Only complete packet boundaries can be valid shortened recordings.
    for(size_t n=0;n<good.size();++n)assert(Load(good.substr(0,n))==(n>=FileHeader+stride&&(n-FileHeader)%stride==0));
    auto b=good;b[0]^=1;assert(!Load(b));b=good;b[5]=1;assert(!Load(b));
    for(uint8_t version:{uint8_t(0),uint8_t(1),uint8_t(5)}){b=good;b[4]=char(version);assert(!Load(b));}
    b=good;Put(b,FileHeader+4,0xffffffffu);assert(!Load(b,nullptr,"recording_bounds"));
    b=good;Put(b,FileHeader,120001);assert(!Load(b,nullptr,"recording_bounds"));
    b=good;Put(b,FileHeader+2*stride,50);assert(!Load(b,nullptr,"recording_bounds"));
    b=good;b[FileHeader+Prefix+40]^=1;assert(!Load(b,nullptr,"recording_invalid_packet"));
    b=good;b.push_back('x');assert(!Load(b,nullptr,"recording_truncated_or_capacity"));
    std::istringstream in(good,std::ios::binary);std::vector<npc_replay::Record> rows;std::string error;uint32_t start=0,pid=0;
    assert(npc_replay::Read(in,rows,error,&start,&pid)&&start==SourceStart&&pid==SourcePid&&rows.size()==3);
    for(const auto& row:rows)assert(row.pose.empty()&&row.pair.empty()&&row.lifecycle.empty());
}
void LegacyReadable(){
    const auto s=State();const auto bytes=Movement(s);const auto pose=Pose(s);const auto pair=Pair(s);
    std::array<uint8_t,npc_snapshot::MaxBytes> poseBytes{};const auto pn=npc_snapshot::Encode(pose,poseBytes.data(),poseBytes.size());assert(pn);
    std::array<uint8_t,npc_paired::MaxBytes> pairBytes{};const auto qn=npc_paired::Encode(pair,pairBytes.data(),pairBytes.size());assert(qn);
    // Construct old framing explicitly. Current Write always produces v4.
    for(unsigned version:{2u,3u}){
        const unsigned prefix=version==2?8:16;std::string file(FileHeader+prefix,'\0');Put(file,0,npc_replay::Magic);file[4]=char(version);
        if(version==3){Put(file,8,SourceStart);Put(file,12,SourcePid);}
        Put(file,FileHeader,0);Put(file,FileHeader+4,bytes.size());
        if(version==3){Put(file,FileHeader+8,pn);Put(file,FileHeader+12,qn);}
        file.append(reinterpret_cast<const char*>(bytes.data()),bytes.size());
        if(version==3){file.append(reinterpret_cast<const char*>(poseBytes.data()),pn);file.append(reinterpret_cast<const char*>(pairBytes.data()),qn);}
        std::istringstream in(file,std::ios::binary);std::vector<npc_replay::Record> rows;std::string error;uint32_t start=1,pid=1;
        assert(npc_replay::Read(in,rows,error,&start,&pid)&&rows.size()==1&&rows[0].lifecycle.empty());
        assert(start==(version==3?SourceStart:0)&&pid==(version==3?SourcePid:0));
        assert(rows[0].bytes==bytes&&rows[0].pose.empty()==(version==2)&&rows[0].pair.empty()==(version==2));
        for(size_t n=0;n<file.size();++n)assert(!Load(file.substr(0,n)));
        if(version==2){auto bad=file;bad[8]=1;assert(!Load(bad,nullptr,"recording_version"));}
    }
}
void Lifecycle(){
    const auto good=LifecycleFile();auto s=State();const auto movement=Movement(s);const size_t row=FileHeader+Prefix+movement.size();
    const size_t packet=row+Prefix+movement.size();std::vector<npc_replay::Record> rows;
    assert(Load(good,&rows)&&rows.size()==2&&rows[0].lifecycle.empty()&&!rows[1].lifecycle.empty());
    npc_lifecycle::Packet life;assert(npc_lifecycle::Decode(rows[1].lifecycle.data(),rows[1].lifecycle.size(),life));
    assert(life.kind==npc_lifecycle::Kind::Despawn&&life.epoch==s.epoch&&npc_position::SamePath(life.event.path,s.path)&&life.event.incarnation==s.incarnation);
    assert(life.event.sourceMs==0&&life.event.revision==19&&rows[1].at==64);
    for(size_t n=row+1;n<good.size();++n)assert(!Load(good.substr(0,n)));
    auto bad=good;Put(bad,row+16,npc_lifecycle::MaxBytes+1);assert(!Load(bad,nullptr,"recording_bounds"));
    bad=good;Put(bad,row+16,79);bad.resize(packet+79);assert(!Load(bad,nullptr,"recording_invalid_lifecycle"));
    bad=good;bad.push_back('x');assert(!Load(bad,nullptr,"recording_truncated_or_capacity"));
    for(size_t offset:{size_t(8),size_t(16),size_t(24),size_t(28),size_t(40),size_t(80+12)}){
        bad=good;bad[packet+offset]^=1;assert(!Load(bad,nullptr,"recording_invalid_lifecycle"));
    }
    for(size_t offset:{size_t(0),size_t(4),size_t(7),size_t(48)}){bad=good;bad[packet+offset]^=1;assert(!Load(bad,nullptr,"recording_invalid_lifecycle"));}
    bad=good;bad[packet+5]=1;assert(!Load(bad,nullptr,"recording_invalid_lifecycle"));
    bad=good;Put(bad,packet+32,0,8);assert(!Load(bad,nullptr,"recording_invalid_lifecycle"));
    // Authentic pose/pair payloads sharing the movement identity are still
    // incompatible with a tombstone row. Refuse both writer and reader paths.
    s.sequence+=1;s.sampleTimeMs=0;const auto bytes=Movement(s);auto event=Life(s);const auto pose=Pose(s);const auto pair=Pair(s);
    for(bool withPose:{false,true}){
        std::ostringstream out(std::ios::binary);assert(npc_replay::WriteHeader(out));const auto before=out.str();
        assert(!npc_replay::Write(out,64,bytes.data(),unsigned(bytes.size()),withPose?&pose:nullptr,withPose?nullptr:&pair,&event));
        assert(out.str()==before);
        std::vector<uint8_t> extra(withPose?npc_snapshot::MaxBytes:npc_paired::MaxBytes);
        const auto n=withPose?npc_snapshot::Encode(pose,extra.data(),extra.size()):npc_paired::Encode(pair,extra.data(),extra.size());assert(n);
        bad=good;Put(bad,row+(withPose?8:12),n);bad.insert(packet,reinterpret_cast<const char*>(extra.data()),n);
        assert(!Load(bad,nullptr,"recording_invalid_lifecycle"));
    }
    for(unsigned mismatch=0;mismatch<4;++mismatch){auto wrong=event;
        if(mismatch==0)wrong.kind=npc_lifecycle::Kind::Applied;if(mismatch==1)++wrong.epoch.clientGeneration;
        if(mismatch==2)++wrong.event.incarnation;if(mismatch==3)++wrong.event.path.ids[3];
        std::ostringstream out(std::ios::binary);assert(npc_replay::WriteHeader(out));const auto before=out.str();
        assert(!npc_replay::Write(out,64,bytes.data(),unsigned(bytes.size()),nullptr,nullptr,&wrong)&&out.str()==before);
    }
}
}
int main(){Framing();LegacyReadable();Lifecycle();std::puts("NPC replay v4 lifecycle and legacy v2/v3 framing checks passed");}
