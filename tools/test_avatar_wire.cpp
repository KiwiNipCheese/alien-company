#include "net/avatar_wire.h"
#include <cassert>
#include <cstdio>
#include <limits>
using namespace aimp;
avatar::Frame Frame(unsigned count=69,uint32_t seq=1){avatar::Frame f;f.bones.count=count;f.bones.sequence=seq;
    f.health=700;f.mode=6;f.posture=1;f.root[0]=10;f.yaw=.5f;
    for(unsigned i=0;i<count;++i){f.bones.hash[i]=i+1;f.bones.model[i].t[1]=float(i)*.02f;}return f;}
void Announce(avatar::Receiver& r,uint64_t stream=44,uint32_t generation=1){uint8_t p[24];assert(r.Announce(p,avatar::Hello(stream,generation,p)));}
int main(){
    uint8_t bytes[avatar::MaxBytes],p[avatar::MaxPacket];avatar::Frame decoded;auto f=Frame();
    auto size=avatar::Encode(f,bytes,sizeof(bytes));assert(size==3112);
    assert(avatar::Decode(bytes,size,decoded)&&decoded.health==700&&decoded.bones.count==69&&decoded.root[0]==10);
    assert(!avatar::Decode(bytes,size-1,decoded));assert(!avatar::Decode(bytes,size+1,decoded));
    assert(avatar::Loopback(f,decoded));assert(avatar::Loopback(Frame(256),decoded));
    auto invalid=f;invalid.mode=256;assert(!avatar::Encode(invalid,bytes,sizeof(bytes)));
    invalid=f;invalid.posture=8;assert(!avatar::Valid(invalid));invalid=f;invalid.health=65536;assert(!avatar::Valid(invalid));
    invalid=f;invalid.root[1]=std::numeric_limits<float>::quiet_NaN();assert(!avatar::Valid(invalid));
    invalid=f;invalid.sight.valid=2;assert(!avatar::Valid(invalid));
    invalid=f;invalid.sight.upper.x=1;assert(!avatar::Valid(invalid)); // Unavailable must be canonical zero.
    invalid=f;invalid.sight={1,{0,11,0},{0,0,0}};assert(!avatar::Valid(invalid));
    f.sight={1,{.1f,1.6f,.2f},{.1f,.24f,.2f}};assert(avatar::Loopback(f,decoded));
    assert(decoded.sight.valid&&decoded.sight.upper.y==1.6f&&decoded.sight.lower.y==.24f);
    {avatar::Receiver old;uint8_t hello[24];avatar::Hello(44,1,hello);bones::Put(hello+20,1);
     assert(!old.Announce(hello,24));}
    size=avatar::Encode(f,bytes,sizeof(bytes));const unsigned chunks=unsigned((size+avatar::ChunkBytes-1)/avatar::ChunkBytes);
    avatar::Receiver r;auto n=avatar::Chunk(bytes,size,44,1,1,0,p);assert(r.Accept(p,n,100)==avatar::Result::Rejected);
    Announce(r);assert(r.Accept(p,n,100)==avatar::Result::Partial);assert(r.Accept(p,n,120)==avatar::Result::Duplicate);
    for(unsigned i=chunks;i>1;--i){n=avatar::Chunk(bytes,size,44,1,1,i-1,p);assert(r.Accept(p,n,130)==(i==2?avatar::Result::Complete:avatar::Result::Partial));}
    assert(r.Fresh(380)&&!r.Fresh(381));assert(r.latest.bones.sequence==1);
    assert(r.Accept(p,n,140)==avatar::Result::Rejected);assert(r.completedAt==130);
    // Missing fragments expire; same sequence cannot resurrect. Newer succeeds.
    r.Reset();Announce(r);n=avatar::Chunk(bytes,size,44,1,1,0,p);assert(r.Accept(p,n,100)==avatar::Result::Partial);
    n=avatar::Chunk(bytes,size,44,1,1,1,p);assert(r.Accept(p,n,351)==avatar::Result::Rejected);
    assert(!r.hasFrame);f.bones.sequence=2;size=avatar::Encode(f,bytes,sizeof(bytes));
    for(unsigned i=0;i<chunks;++i){n=avatar::Chunk(bytes,size,44,1,2,i,p);assert(r.Accept(p,n,400)==(i+1==chunks?avatar::Result::Complete:avatar::Result::Partial));}
    // Wrong sender lifetime and inconsistent fragment headers never complete.
    n=avatar::Chunk(bytes,size,55,1,2,0,p);assert(r.Accept(p,n,400)==avatar::Result::Rejected);
    n=avatar::Chunk(bytes,size,44,2,2,0,p);assert(r.Accept(p,n,400)==avatar::Result::Rejected);
    Announce(r,44,2);assert(!r.hasFrame);uint8_t hello[24];assert(!r.Announce(hello,avatar::Hello(44,1,hello)));
    n=avatar::Chunk(bytes,size,44,2,2,0,p);assert(r.Accept(p,n,400)==avatar::Result::Partial);
    p[avatar::HeaderBytes]^=1;assert(r.Accept(p,n,401)==avatar::Result::Rejected);
    for(unsigned i=1;i<chunks;++i){n=avatar::Chunk(bytes,size,44,2,2,i,p);assert(r.Accept(p,n,402)==avatar::Result::Rejected);}
    for(size_t length=0;length<avatar::HeaderBytes;++length)assert(r.Accept(p,length,403)==avatar::Result::Rejected);
    for(unsigned at: {24u,28u,32u,36u}){n=avatar::Chunk(bytes,size,44,2,3,0,p);bones::Put(p+at,0xFFFFFFFF);assert(r.Accept(p,n,404)==avatar::Result::Rejected);}
    assert(avatar::Newer(1,0xFFFFFFFF)&&!avatar::Newer(0xFFFFFFFF,1));
    puts("avatar wire PASS: full snapshots, reverse-order/duplicate/drop/timeout, malformed bounds, poisoned fragments, stream/generation, freshness, wrap ordering");
}
