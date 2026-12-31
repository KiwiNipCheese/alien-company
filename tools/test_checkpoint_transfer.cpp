// Host -> client CHSV01 transfer frames and client reassembly (pure). The
// production channel/native path is covered by test_load_channel.cpp.
#include "net/checkpoint_transfer.h"
#include <cassert>
#include <cstdio>
#include <vector>
using namespace aimp;
namespace ct=checkpoint_transfer;
namespace {
load_wire::Identity Id(){load_wire::Identity i;i.executable.fill(1);i.module.fill(2);i.archive.fill(3);i.checkpoint.fill(4);return i;}
// Noise: nothing to pack, so every chunk travels raw and exact.
std::vector<uint8_t> Image(uint32_t size){std::vector<uint8_t> b(size);uint32_t v=2463534242u;for(auto& x:b){v^=v<<13;v^=v>>17;v^=v<<5;x=uint8_t(v>>11);}return b;}
ct::Frame Offer(uint32_t size){ct::Frame f;f.kind=ct::Kind::Offer;f.hostNonce=11;f.clientNonce=22;f.size=size;
    f.chunkCount=ct::ChunkCount(size);f.identity=Id();return f;}
ct::Frame Chunk(const std::vector<uint8_t>& image,uint32_t index,uint32_t attempt=1){
    ct::Frame f=Offer(uint32_t(image.size()));f.kind=ct::Kind::Chunk;f.attempt=attempt;f.index=index;
    f.length=ct::ChunkLength(f.size,index);f.payload=image.data()+size_t(index)*ct::ChunkBytes;return f;}
bool Decodes(const std::vector<uint8_t>& bytes,ct::Frame& out){return ct::Decode(bytes.data(),unsigned(bytes.size()),out);}
// A decoded chunk's payload points into the received buffer: keep both alive.
struct Received{std::vector<uint8_t> bytes;ct::Frame frame;};
Received Wire(const ct::Frame& f){Received r;r.bytes=ct::Encode(f);assert(!r.bytes.empty()&&Decodes(r.bytes,r.frame));return r;}
void Packed(){
    namespace bp=block_pack;
    auto round=[](const std::vector<uint8_t>& in){const auto p=bp::Pack(in.data(),unsigned(in.size()));std::vector<uint8_t> out(in.size(),0xCC);
        assert(!p.empty()&&bp::Unpack(p.data(),unsigned(p.size()),out.data(),unsigned(out.size()))&&out==in);
        // Cut short, or asked for another size: refused, never read or written outside.
        for(unsigned n=0;n<p.size();n+=1+unsigned(p.size()/97))assert(!bp::Unpack(p.data(),n,out.data(),unsigned(out.size())));
        assert(!bp::Unpack(p.data(),unsigned(p.size()),out.data(),unsigned(out.size()-1)));return p.size();};
    assert(round(std::vector<uint8_t>(ct::ChunkBytes,0))<400);                 // an empty chunk
    for(uint32_t n:{1u,3u,4u,5u,18u,19u,270u,65535u,65536u}){round(Image(n));round(std::vector<uint8_t>(n,7));}
    std::vector<uint8_t> save(ct::ChunkBytes);const auto noise=Image(ct::ChunkBytes);for(unsigned i=0;i<save.size();++i)save[i]=i%64<10?noise[i]:uint8_t(i%64<20?i/640:0);
    assert(round(save)<save.size()/2);
    // Damaged input never writes outside its block.
    auto p=bp::Pack(save.data(),unsigned(save.size()));std::vector<uint8_t> out(save.size()+64,0xA5);
    for(unsigned i=0;i<p.size();i+=7){auto bad=p;bad[i]^=uint8_t(1+i%255);bp::Unpack(bad.data(),unsigned(bad.size()),out.data(),unsigned(save.size()));
        for(unsigned k=0;k<64;++k)assert(out[save.size()+k]==0xA5);}
    // Through the wire: smaller, the same bytes, and still bound to its exact length.
    std::vector<uint8_t> image(2097152);std::memcpy(image.data()+5*ct::ChunkBytes,save.data(),save.size());
    size_t sent=0;ct::Assembly a;assert(a.Begin(Offer(2097152)));
    for(uint32_t n=0;n<32;++n){auto r=Wire(Chunk(image,n));sent+=r.bytes.size();assert(r.bytes[7]==1&&a.Store(r.frame)==ct::Stored::New);
        ct::Frame f;assert(!ct::Decode(r.bytes.data(),unsigned(r.bytes.size()-1),f));}
    assert(a.Complete()&&a.bytes==image&&sent<image.size()/20);
}
}
int main(){
    Packed();
    // Fixed geometry: retail 2 MiB checkpoints are exactly 32 full chunks.
    assert(ct::ChunkCount(2097152)==32&&ct::ChunkLength(2097152,31)==ct::ChunkBytes&&!ct::ChunkLength(2097152,32));
    assert(ct::ChunkCount(ct::ChunkBytes+1)==2&&ct::ChunkLength(ct::ChunkBytes+1,1)==1&&ct::MaxChunks==64&&!ct::ChunkCount(0));
    const auto image=Image(2097152);
    {   // Offer: exact header, every truncation, reserved/version/geometry/identity bytes.
        const auto offer=Offer(2097152);const auto bytes=ct::Encode(offer);ct::Frame back;
        assert(bytes.size()==ct::HeaderBytes&&Decodes(bytes,back)&&back.kind==ct::Kind::Offer&&back.identity==offer.identity);
        assert(back.size==2097152&&back.chunkCount==32&&back.hostNonce==11&&back.clientNonce==22&&!back.payload);
        for(unsigned n=0;n<bytes.size();++n)assert(!ct::Decode(bytes.data(),n,back));
        auto bad=bytes;bad.push_back(0);assert(!Decodes(bad,back));
        bad=bytes;bad[7]=1;assert(!Decodes(bad,back));
        bad=bytes;bad[4]=1;assert(!Decodes(bad,back));
        bad=bytes;bad[6]=9;assert(!Decodes(bad,back));
        bad=bytes;load_wire::Put(bad.data()+32,ct::ChunkBytes/2,4);assert(!Decodes(bad,back));
        bad=bytes;load_wire::Put(bad.data()+36,33,4);assert(!Decodes(bad,back));
        bad=bytes;load_wire::Put(bad.data()+28,ct::MaxImageBytes+ct::ChunkBytes,4);load_wire::Put(bad.data()+36,65,4);assert(!Decodes(bad,back));
        bad=bytes;load_wire::Put(bad.data()+28,100,4);load_wire::Put(bad.data()+36,1,4);assert(!Decodes(bad,back));
        bad=bytes;std::memset(bad.data()+144,0,32);assert(!Decodes(bad,back));
        bad=bytes;std::memset(bad.data()+80,0,32);assert(!Decodes(bad,back));
        bad=bytes;load_wire::Put(bad.data()+24,1,4);assert(!Decodes(bad,back));
        bad=bytes;load_wire::Put(bad.data()+8,0,8);assert(!Decodes(bad,back));
        auto zero=offer;zero.clientNonce=0;assert(ct::Encode(zero).empty());
    }
    {   // Fetch carries an attempt and the resume index.
        auto fetch=Offer(2097152);fetch.kind=ct::Kind::Fetch;assert(ct::Encode(fetch).empty());
        fetch.attempt=2;fetch.index=5;const auto back=Wire(fetch).frame;assert(back.kind==ct::Kind::Fetch&&back.attempt==2&&back.index==5);
        fetch.index=32;assert(ct::Encode(fetch).empty());
        fetch.index=0;fetch.length=1;assert(ct::Encode(fetch).empty());
    }
    {   // Chunk: payload points into the received buffer; lengths are exact.
        const auto chunk=Chunk(image,31);const auto bytes=ct::Encode(chunk);ct::Frame back;
        assert(bytes.size()==ct::HeaderBytes+ct::ChunkBytes&&Decodes(bytes,back)&&back.payload==bytes.data()+ct::HeaderBytes);
        assert(!std::memcmp(back.payload,image.data()+size_t(31)*ct::ChunkBytes,ct::ChunkBytes)&&back.index==31&&back.attempt==1);
        assert(!ct::Decode(bytes.data(),unsigned(bytes.size()-1),back)); // truncated in transit
        auto longer=bytes;longer.push_back(0);assert(!Decodes(longer,back));
        auto declared=bytes;load_wire::Put(declared.data()+44,ct::ChunkBytes-1,4);assert(!Decodes(declared,back));
        auto noPayload=chunk;noPayload.payload=nullptr;assert(ct::Encode(noPayload).empty());
        auto noAttempt=chunk;noAttempt.attempt=0;assert(ct::Encode(noAttempt).empty());
        uint8_t small[ct::HeaderBytes];assert(!ct::Encode(chunk,small,sizeof(small)));
        const auto odd=Image(ct::ChunkBytes*2+100);const auto last=Chunk(odd,2);assert(last.length==100);
        const auto tail=ct::Encode(last);assert(tail.size()==ct::HeaderBytes+100&&Decodes(tail,back)&&back.length==100);
        auto wrongLast=last;wrongLast.length=ct::ChunkBytes;assert(ct::Encode(wrongLast).empty());
    }
    {   // Out-of-order arrival through the real wire, one duplicate, then completion.
        ct::Assembly a;assert(a.Begin(Offer(2097152))&&a.active&&a.count==32&&!a.Complete()&&!a.FirstMissing());
        for(uint32_t n=0;n<32;++n){
            const auto received=Wire(Chunk(image,(n*7)%32)); // a permutation of 0..31
            assert(a.Store(received.frame)==ct::Stored::New);
            if(n==10)assert(a.Store(received.frame)==ct::Stored::Duplicate&&a.duplicates==1);
            assert(a.Complete()==(n==31));
        }
        assert(a.received==32&&a.FirstMissing()==32&&a.bytes==image&&!a.rejected);
        const auto again=Wire(Chunk(image,0));assert(a.Store(again.frame)==ct::Stored::Duplicate&&a.bytes==image);
    }
    {   // Frames of another host process/image/geometry and malformed chunks never land.
        ct::Assembly a;assert(a.Begin(Offer(2097152)));
        auto f=Chunk(image,0);f.hostNonce=99;assert(a.Store(f)==ct::Stored::Rejected);
        f=Chunk(image,0);f.identity.checkpoint[0]^=1;assert(a.Store(f)==ct::Stored::Rejected);
        f=Chunk(image,0);f.identity.module[0]^=1;assert(a.Store(f)==ct::Stored::Rejected);
        f=Chunk(image,0);f.size=2097152-ct::ChunkBytes;f.chunkCount=31;assert(a.Store(f)==ct::Stored::Rejected);
        f=Chunk(image,0);f.length=ct::ChunkBytes-1;assert(a.Store(f)==ct::Stored::Rejected);
        f=Chunk(image,0);f.payload=nullptr;assert(a.Store(f)==ct::Stored::Rejected);
        f=Chunk(image,0);f.kind=ct::Kind::Offer;assert(a.Store(f)==ct::Stored::Rejected);
        f=Chunk(image,0);f.index=32;assert(a.Store(f)==ct::Stored::Rejected);
        assert(a.rejected==8&&!a.received&&!a.FirstMissing());
        // Resume index is the first hole, not the highest chunk seen.
        for(uint32_t i=0;i<10;++i)assert(a.Store(Chunk(image,i))==ct::Stored::New);
        assert(a.FirstMissing()==10&&a.Store(Chunk(image,20))==ct::Stored::New&&a.FirstMissing()==10&&!a.Complete());
        ct::Assembly restarted;assert(restarted.Begin(Offer(2097152))&&!restarted.received&&restarted.bytes.size()==2097152);
    }
    {   // Offers outside the supported checkpoint bounds never allocate.
        ct::Assembly a;auto bad=Offer(2097152);bad.chunkCount=31;assert(!a.Begin(bad)&&!a.active&&a.bytes.empty());
        assert(!a.Begin(Offer(100))&&!a.Begin(Offer(ct::MaxImageBytes+1))&&!a.Begin(Chunk(image,0))&&a.bytes.empty());
        assert(a.Begin(Offer(ct::MaxImageBytes))&&a.count==ct::MaxChunks);
    }
    std::puts("checkpoint transfer: wire bounds/geometry/reserved bytes, out-of-order + duplicate + truncated + foreign chunks, resume index PASS");
}
