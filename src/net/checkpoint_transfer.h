#pragma once
#include "net/block_pack.h"
#include "net/load_wire.h"
#include <cstdint>
#include <cstring>
#include <vector>

namespace aimp::checkpoint_transfer {
// Host -> client CHSV01 transfer on the load channel's reliable link, before
// the Prepare/Ready/Commit barrier opens. A separate magic leaves the fixed
// 168-byte barrier frames (load_wire.h) unchanged.
//
//   Offer  host -> client  answers a Hello whose build matches but whose
//                          checkpoint digest differs or is absent: the host's
//                          full identity, image size and chunk count.
//   Fetch  client -> host  requests that image, resuming at `index`. Each
//                          retry carries a larger `attempt`.
//   Chunk  host -> client  one <=64 KiB slice, bound to the offered identity.
//
// The client verifies size, TECH_COMMS header and SHA-256 against the offered
// identity and keeps the bytes in memory only (game/transferred_checkpoint.h).
using Digest=load_wire::Digest;
constexpr uint32_t Magic=0x31584341; // "ACX1" as little-endian bytes.
constexpr uint16_t Version=2;   // 2: a chunk's payload may be packed (header byte 7, net/block_pack.h)
enum class Kind:uint8_t { Offer=1,Fetch,Chunk };
constexpr unsigned HeaderBytes=176;
constexpr uint32_t ChunkBytes=64*1024;
// load_wire::SupportedCheckpoint bounds; retail CHSV slots are 2,097,152 bytes.
constexpr uint32_t MinImageBytes=648,MaxImageBytes=4*1024*1024;
constexpr uint32_t MaxChunks=(MaxImageBytes+ChunkBytes-1)/ChunkBytes;
constexpr unsigned MaxFrameBytes=HeaderBytes+ChunkBytes;
struct Frame {
    Kind kind=Kind::Offer;
    uint64_t hostNonce=0,clientNonce=0;
    uint32_t attempt=0,size=0,chunkCount=0,index=0,length=0;
    load_wire::Identity identity;
    const uint8_t* payload=nullptr; // Chunk only, always raw; points into the decoded buffer or `unpacked`.
    std::vector<uint8_t> unpacked;
};
inline uint32_t ChunkCount(uint32_t size){return size?(size+ChunkBytes-1)/ChunkBytes:0;}
inline uint32_t ChunkLength(uint32_t size,uint32_t index){
    const auto count=ChunkCount(size);if(index>=count)return 0;
    return index+1<count?ChunkBytes:size-index*ChunkBytes;
}
inline bool NonZero(const Digest& d){for(auto b:d)if(b)return true;return false;}
inline bool Valid(const Frame& f){
    if(f.kind<Kind::Offer||f.kind>Kind::Chunk||!f.hostNonce||!f.clientNonce)return false;
    if(f.size<MinImageBytes||f.size>MaxImageBytes||f.chunkCount!=ChunkCount(f.size))return false;
    for(const auto* d:{&f.identity.executable,&f.identity.module,&f.identity.archive,&f.identity.checkpoint})
        if(!NonZero(*d))return false;
    switch(f.kind){
    case Kind::Offer:return !f.attempt&&!f.index&&!f.length;
    case Kind::Fetch:return f.attempt&&f.index<f.chunkCount&&!f.length;
    case Kind::Chunk:return f.attempt&&f.index<f.chunkCount&&f.length==ChunkLength(f.size,f.index)&&f.payload;
    }
    return false;
}
inline unsigned FrameBytes(const Frame& f){return HeaderBytes+(f.kind==Kind::Chunk?f.length:0);}
inline bool Encode(const Frame& f,uint8_t* out,unsigned capacity){
    using load_wire::Put;
    if(!out||!Valid(f)||capacity<FrameBytes(f))return false;
    std::memset(out,0,HeaderBytes);
    Put(out,Magic,4);Put(out+4,Version,2);out[6]=uint8_t(f.kind);
    Put(out+8,f.hostNonce,8);Put(out+16,f.clientNonce,8);Put(out+24,f.attempt,4);Put(out+28,f.size,4);
    Put(out+32,ChunkBytes,4);Put(out+36,f.chunkCount,4);Put(out+40,f.index,4);Put(out+44,f.length,4);
    std::memcpy(out+48,f.identity.executable.data(),32);std::memcpy(out+80,f.identity.module.data(),32);
    std::memcpy(out+112,f.identity.archive.data(),32);std::memcpy(out+144,f.identity.checkpoint.data(),32);
    if(f.kind==Kind::Chunk)std::memcpy(out+HeaderBytes,f.payload,f.length);
    return true;
}
inline std::vector<uint8_t> Encode(const Frame& f){
    std::vector<uint8_t> out(Valid(f)?FrameBytes(f):0);
    if(out.empty()||!Encode(f,out.data(),unsigned(out.size()))){out.clear();return out;}
    if(f.kind==Kind::Chunk)if(const auto packed=block_pack::Pack(f.payload,f.length);!packed.empty()&&packed.size()<f.length){
        out[7]=1;std::memcpy(out.data()+HeaderBytes,packed.data(),packed.size());out.resize(HeaderBytes+packed.size());}
    return out;
}
// Exact frame size, version, reserved byte and fixed chunk geometry. The
// payload pointer refers to `in` and is valid only as long as that buffer.
inline bool Decode(const uint8_t* in,unsigned size,Frame& out){
    using load_wire::Get;
    if(!in||size<HeaderBytes||size>MaxFrameBytes||Get(in,4)!=Magic||Get(in+4,2)!=Version||in[7]>1||
       Get(in+32,4)!=ChunkBytes)return false;
    Frame f;f.kind=Kind(in[6]);f.hostNonce=Get(in+8,8);f.clientNonce=Get(in+16,8);
    f.attempt=uint32_t(Get(in+24,4));f.size=uint32_t(Get(in+28,4));f.chunkCount=uint32_t(Get(in+36,4));
    f.index=uint32_t(Get(in+40,4));f.length=uint32_t(Get(in+44,4));
    std::memcpy(f.identity.executable.data(),in+48,32);std::memcpy(f.identity.module.data(),in+80,32);
    std::memcpy(f.identity.archive.data(),in+112,32);std::memcpy(f.identity.checkpoint.data(),in+144,32);
    if(f.kind==Kind::Chunk)f.payload=in+HeaderBytes;
    if(!Valid(f))return false;
    if(in[7]){
        if(f.kind!=Kind::Chunk||size==HeaderBytes)return false;
        f.unpacked.resize(f.length);
        if(!block_pack::Unpack(in+HeaderBytes,size-HeaderBytes,f.unpacked.data(),f.length))return false;
    }else if(size!=FrameBytes(f))return false;
    const bool packed=in[7]!=0;out=std::move(f);if(packed)out.payload=out.unpacked.data();return true;
}

// Client-side reassembly of one offered image. Chunks may arrive in any order
// and more than once (a resumed Fetch restarts at the first missing index);
// only frames bound to the same host process, size and identity are stored.
// Completion is not acceptance: the caller still verifies SHA-256 + header.
enum class Stored:uint8_t { New,Duplicate,Rejected };
struct Assembly {
    load_wire::Identity identity;
    uint64_t hostNonce=0;
    uint32_t size=0,count=0,received=0,duplicates=0,rejected=0;
    std::vector<uint8_t> bytes,have;
    bool active=false;
    bool Begin(const Frame& offer){
        if(offer.kind!=Kind::Offer||!Valid(offer))return false;
        *this={};identity=offer.identity;hostNonce=offer.hostNonce;size=offer.size;count=offer.chunkCount;
        bytes.assign(size,0);have.assign(count,0);active=true;return true;
    }
    bool SameOffer(const Frame& f)const{return active&&f.hostNonce==hostNonce&&f.size==size&&f.identity==identity;}
    Stored Store(const Frame& chunk){
        if(chunk.kind!=Kind::Chunk||!SameOffer(chunk)||chunk.chunkCount!=count||chunk.index>=count||
           chunk.length!=ChunkLength(size,chunk.index)||!chunk.payload){++rejected;return Stored::Rejected;}
        if(have[chunk.index]){++duplicates;return Stored::Duplicate;}
        std::memcpy(bytes.data()+size_t(chunk.index)*ChunkBytes,chunk.payload,chunk.length);
        have[chunk.index]=1;++received;return Stored::New;
    }
    bool Complete()const{return active&&count&&received==count;}
    uint32_t FirstMissing()const{for(uint32_t i=0;i<count;++i)if(!have[i])return i;return count;}
};
}
