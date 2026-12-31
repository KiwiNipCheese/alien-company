#include "net/npc_snapshot.h"
#include <cassert>
#include <cstdio>
#include <limits>
#include <vector>
using namespace aimp::npc_snapshot;
Frame Fixture(uint32_t sequence=1,unsigned count=128){
    Frame f;f.binding.session=1;f.binding.load=2;f.binding.object=3;f.binding.incarnation=4;
    f.binding.templateKey=5;f.binding.rigKey=6;f.binding.manifest[0]=7;f.hostTick=sequence*50;
    f.maxHealth=1000;f.presentation.health=700;f.presentation.mode=1;
    f.presentation.bones.sequence=sequence;f.presentation.bones.count=count;
    for(unsigned i=0;i<count;++i)f.presentation.bones.hash[i]=i+1;
    f.action.kind=Activity::Locomotion;f.action.revision=1;f.action.elapsedMs=sequence*50;
    f.velocity[0]=1;return f;
}
std::vector<std::vector<uint8_t>> Pack(const Frame& f){
    std::vector<uint8_t> bytes(MaxBytes);auto n=Encode(f,bytes.data(),bytes.size());assert(n);
    std::vector<std::vector<uint8_t>> out;
    for(unsigned i=0;i<(n+ChunkBytes-1)/ChunkBytes;++i){std::vector<uint8_t> packet(MaxPacket);
        auto size=Chunk(f,bytes.data(),n,i,packet.data());assert(size&&size<=1200);packet.resize(size);out.push_back(packet);}
    return out;
}
Result Feed(Receiver& r,const Frame& f,uint64_t now){auto packets=Pack(f);Result result=Result::Rejected;
    for(auto it=packets.rbegin();it!=packets.rend();++it)result=r.Accept(9,it->data(),it->size(),now);return result;}
#include "coverage_cases.inc"
int main(){
    CoverageCases();
    static Receiver receiver,other;auto f=Fixture();Frame decoded;
    assert(receiver.Begin(9,f.binding));assert(Feed(receiver,f,100)==Result::Complete);
    assert(receiver.Read(100,decoded)&&decoded.binding==f.binding&&decoded.presentation.bones.count==128);
    assert(!receiver.Fresh(99)&&receiver.Fresh(350)&&!receiver.Fresh(351));
    assert(Feed(receiver,f,300)==Result::Rejected&&!receiver.Fresh(351)); // duplicates cannot renew lease
    auto next=Fixture(2);auto packets=Pack(next);assert(packets.size()>1);
    assert(receiver.Accept(8,packets[0].data(),packets[0].size(),150)==Result::Rejected);
    assert(receiver.Accept(9,packets[0].data(),packets[0].size(),150)==Result::Partial);
    assert(receiver.Accept(9,packets[0].data(),packets[0].size(),151)==Result::Duplicate);
    auto corrupt=packets[0];corrupt.back()^=1;
    assert(receiver.Accept(9,corrupt.data(),corrupt.size(),152)==Result::Rejected);
    assert(Feed(receiver,next,153)==Result::Rejected); // poisoned sequence cannot restart
    assert(Feed(receiver,Fixture(3),160)==Result::Complete);
    auto stale=Fixture(4);packets=Pack(stale);
    assert(receiver.Accept(9,packets[0].data(),packets[0].size(),200)==Result::Partial);
    assert(receiver.Accept(9,packets[1].data(),packets[1].size(),451)==Result::Rejected);
    assert(Feed(receiver,Fixture(5),452)==Result::Complete); // recover after missing chunks
    auto second=Fixture(1);second.binding.object=33;assert(other.Begin(9,second.binding));
    auto pa=Pack(Fixture(6)),pb=Pack(second);
    for(unsigned i=0;i<pa.size();++i){
        assert(other.Accept(9,pa[i].data(),pa[i].size(),500)==Result::Rejected);
        assert(receiver.Accept(9,pa[i].data(),pa[i].size(),500)==(i+1==pa.size()?Result::Complete:Result::Partial));
        assert(other.Accept(9,pb[i].data(),pb[i].size(),500)==(i+1==pb.size()?Result::Complete:Result::Partial));
    }
    auto wrong=Fixture(7);wrong.binding.rigKey++;assert(Feed(receiver,wrong,501)==Result::Rejected);
    wrong=Fixture(8);wrong.binding.incarnation++;assert(Feed(receiver,wrong,502)==Result::Rejected);
    wrong=Fixture(8);wrong.action.phase=2;assert(Feed(receiver,wrong,502)==Result::Rejected); // transition needs revision
    auto dead=Fixture(9);dead.presentation.health=0;dead.action.kind=Activity::Dead;dead.action.revision=2;
    assert(Feed(receiver,dead,510)==Result::Complete);
    auto alive=Fixture(10);alive.action.revision=3;assert(Feed(receiver,alive,520)==Result::Rejected);
    alive.binding.incarnation++;assert(receiver.Begin(9,alive.binding));assert(Feed(receiver,alive,521)==Result::Complete);
    std::vector<uint8_t> encoded(MaxBytes);auto n=Encode(alive,encoded.data(),encoded.size());assert(n);
    assert(!Decode(encoded.data(),n-1,decoded));encoded[144]=1;assert(!Decode(encoded.data(),n,decoded));
    alive.velocity[0]=std::numeric_limits<float>::quiet_NaN();assert(!Encode(alive,encoded.data(),encoded.size()));
    auto maximum=Fixture(1,256);assert(receiver.Begin(9,maximum.binding));assert(Feed(receiver,maximum,600)==Result::Complete);
    auto mixedA=Pack(Fixture(2)),mixedB=mixedA;auto changed=Fixture(2);changed.presentation.root[0]=10;mixedB=Pack(changed);
    assert(receiver.Accept(9,mixedA[0].data(),mixedA[0].size(),610)==Result::Partial);
    assert(receiver.Accept(9,mixedB[1].data(),mixedB[1].size(),611)==Result::Rejected);
    auto damaged=Pack(Fixture(3));damaged.back().back()^=1;
    for(unsigned i=0;i<damaged.size();++i)assert(receiver.Accept(9,damaged[i].data(),damaged[i].size(),620)==
        (i+1==damaged.size()?Result::Rejected:Result::Partial));
    assert(Feed(receiver,Fixture(4),630)==Result::Complete);
    auto wrap=Fixture(0xFFFFFFFF);wrap.hostTick=1000;wrap.action.elapsedMs=100;assert(receiver.Begin(9,wrap.binding));
    assert(Feed(receiver,wrap,640)==Result::Complete);auto wrapped=Fixture(1);wrapped.hostTick=1001;wrapped.action.elapsedMs=101;
    assert(Feed(receiver,wrapped,650)==Result::Complete);
    assert(!receiver.Begin(0,maximum.binding)&&!receiver.Fresh(600));
    puts("NPC snapshots: full pose/state, fragmentation, two actors, authority, loss, conflict, expiry, rig/lifetime, revision, death and bounds passed");
}

