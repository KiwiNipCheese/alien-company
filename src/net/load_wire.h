#pragma once
#include "game/active_level.h"
#include <array>
#include <cstdint>
#include <cstring>

namespace aimp::load_wire {
using Digest=std::array<uint8_t,32>;
struct Identity {
    Digest executable{},module{},archive{},checkpoint{};
    bool operator==(const Identity&) const = default;
};
// Conclude: like Abort, but the session ended on purpose (a level exit): the
// peer ends its session too and neither endpoint relaunches automatically.
enum class Kind:uint8_t { Hello=1,Prepare,Ready,Commit,Loaded,Resume,Active,Abort,Conclude,
    // Host -> a client that asks to join while the copy of its last game is still being removed: sequence 0 wait, 1 this host
    // process cannot take a partner any more (its player may restart it whenever it suits them; the mod never does).
    Busy };
// Abort and Conclude end the barrier. Each is honoured whatever loot seed its
// sender had adopted (a failure can precede Prepare), so neither needs one.
// Busy, sequence: why the friend waits. Film and paused: the host's world stands still, no image can be made (image_wait_policy.h).
// Opening: the host's mission has just begun and its player cannot move yet, or its game is loading that beginning (opening_policy.h).
// BusyForGood ("the host has to restart its game") is no longer sent by anybody. BusyNeedsLoad: a body the
// engine will not let go; the host's next level or save load clears it, and its game says so on its own screen.
constexpr uint32_t BusyClearing=0,BusyForGood=1,BusyFilm=2,BusyPaused=3,BusyOpening=4,BusyNeedsLoad=5,BusyElsewhere=6,
    BusySaveQuestion=8,      // its save manager works or asks something ("Overwrite save data?"): no image is made meanwhile
    BusyDown=9,              // its own player is dead: the save it loads next is the world to join
    BusyVersion=7;   // the two PCs have different versions of the mod (or of the game); one before 0.10.25 does not know this answer and drops it
inline bool Terminal(Kind k){return k==Kind::Abort||k==Kind::Conclude;}
constexpr uint32_t Magic=0x31444C41; // ALD1, independent of the legacy pose protocol.
constexpr unsigned Bytes=168;
struct Message {
    Kind kind=Kind::Hello;
    uint64_t hostNonce=0,clientNonce=0;
    uint32_t sequence=0,generation=0;
    // The barrier's loot seed (game/loot_seed.h): chosen by the host, sent in
    // Prepare/Commit/Resume and echoed by the client in Ready/Loaded/Active.
    // Hello has none (0); Abort and Conclude carry whatever their sender had.
    uint32_t lootSeed=0;
    // Cycle flags (bytes 36..39, formerly reserved). HostStays: the host keeps
    // its running world and serves a fresh image of it (rejoin, late join);
    // only the client loads, and the host's generation does not change. Set
    // by the host in Prepare/Commit/Resume and echoed by the client from
    // Ready on; never in Hello.
    uint32_t flags=0;
    Identity identity;
    // JoinArrival (host-stays host frames only: Prepare/Commit/Resume): where
    // the joining client's player stands after its load (game/join_arrival.h),
    // a navmesh floor point beside the host. Encoded as 16 bytes after the
    // identity (x, y, z, 0), so such a frame is ArrivalBytes long.
    // Spread ([net] arrival_spread, host frames Prepare/Commit/Resume of a
    // barrier where both load, never with HostStays): the host will choose a
    // point beside itself once its own load is done and send it as JoinArrival;
    // the client waits for it (bounded) before Loaded.
    float arrival[3]{};
};
constexpr uint32_t HostStays=1,JoinArrival=2,Spread=4,KnownFlags=HostStays|JoinArrival|Spread;
inline bool HostBarrierFrame(Kind k){return k==Kind::Prepare||k==Kind::Commit||k==Kind::Resume;}
constexpr unsigned ArrivalBytes=Bytes+16,MaxBytes=ArrivalBytes;
inline unsigned Size(const Message& m){return (m.flags&JoinArrival)?ArrivalBytes:Bytes;}
inline void Put(uint8_t* p,uint64_t v,unsigned n){for(unsigned i=0;i<n;++i)p[i]=uint8_t(v>>(i*8));}
inline uint64_t Get(const uint8_t* p,unsigned n){uint64_t v=0;for(unsigned i=0;i<n;++i)v|=uint64_t(p[i])<<(i*8);return v;}
inline bool SameBuild(const Identity& a,const Identity& b){
    return a.executable==b.executable&&a.module==b.module&&a.archive==b.archive;
}
// Same executable and module; the level archive may differ. A joining client's Hello names the
// archive of its own save's level: a host whose checkpoint is in another session level still offers
// it, and the client adopts it only once its own installed archive of that level matches the
// level's canonical manifest (CheckpointLevelIdentityRead), i.e. SameBuild with the host.
inline bool SameRuntime(const Identity& a,const Identity& b){
    return a.executable==b.executable&&a.module==b.module;
}
inline bool HasCheckpoint(const Identity& i){for(auto b:i.checkpoint)if(b)return true;return false;}
inline bool Valid(const Message& m){
    if(m.kind<Kind::Hello||m.kind>Kind::Busy||!m.clientNonce)return false;
    if(m.flags&~KnownFlags)return false;
    if((m.flags&Spread)&&((m.flags&HostStays)||!HostBarrierFrame(m.kind)))return false;
    if(m.flags&JoinArrival){
        if(!(m.flags&(HostStays|Spread))||!HostBarrierFrame(m.kind))return false;
        for(float v:m.arrival)if(!(v==v)||v>100000.f||v<-100000.f)return false;
    }
    if(m.kind==Kind::Busy){if(!m.hostNonce||m.lootSeed||m.flags||m.sequence>BusyDown)return false;}
    else if(m.kind==Kind::Hello){if(m.hostNonce||m.sequence||m.lootSeed||m.flags)return false;}
    else if(!m.hostNonce||!m.sequence||(!Terminal(m.kind)&&!m.lootSeed))return false;
    for(const auto* d:{&m.identity.executable,&m.identity.module,&m.identity.archive,&m.identity.checkpoint}){
        // A joining client without a supported local CHSV01 says so with a
        // zero checkpoint digest, in Hello only; the host then offers its own.
        if(d==&m.identity.checkpoint&&(m.kind==Kind::Hello||m.kind==Kind::Busy))continue;
        bool nonzero=false;for(auto b:*d)nonzero|=b!=0;if(!nonzero)return false;
    }
    return true;
}
// Writes Size(m) bytes.
inline bool Encode(const Message& m,uint8_t* out,unsigned capacity){
    if(!out||!Valid(m)||capacity<Size(m))return false;std::memset(out,0,Size(m));
    Put(out,Magic,4);Put(out+4,1,2);out[6]=uint8_t(m.kind);
    Put(out+8,m.hostNonce,8);Put(out+16,m.clientNonce,8);Put(out+24,m.sequence,4);Put(out+28,m.generation,4);
    Put(out+32,m.lootSeed,4);Put(out+36,m.flags,4);
    std::memcpy(out+40,m.identity.executable.data(),32);std::memcpy(out+72,m.identity.module.data(),32);
    std::memcpy(out+104,m.identity.archive.data(),32);std::memcpy(out+136,m.identity.checkpoint.data(),32);
    if(m.flags&JoinArrival)std::memcpy(out+Bytes,m.arrival,12);
    return true;
}
inline bool Decode(const uint8_t* in,unsigned size,Message& out){
    if(!in||(size!=Bytes&&size!=ArrivalBytes)||Get(in,4)!=Magic||Get(in+4,2)!=1||in[7])return false;
    Message m;m.kind=Kind(in[6]);m.hostNonce=Get(in+8,8);m.clientNonce=Get(in+16,8);
    m.sequence=uint32_t(Get(in+24,4));m.generation=uint32_t(Get(in+28,4));m.lootSeed=uint32_t(Get(in+32,4));m.flags=uint32_t(Get(in+36,4));
    std::memcpy(m.identity.executable.data(),in+40,32);std::memcpy(m.identity.module.data(),in+72,32);
    std::memcpy(m.identity.archive.data(),in+104,32);std::memcpy(m.identity.checkpoint.data(),in+136,32);
    // The length is the flag's: an arrival exactly when JoinArrival, its padding zero.
    if((size==ArrivalBytes)!=((m.flags&JoinArrival)!=0))return false;
    if(size==ArrivalBytes){std::memcpy(m.arrival,in+Bytes,12);if(Get(in+Bytes+12,4))return false;}
    if(!Valid(m))return false;out=m;return true;
}
inline constexpr unsigned CheckpointLevelBytes=64;
// The native level name a CHSV header carries at +32 (e.g. "Production\Tech_Comms"),
// NUL-terminated within 64 bytes, after the IAAC v18 header checks.
inline bool CheckpointLevel(const uint8_t* bytes,unsigned count,char (&out)[CheckpointLevelBytes]){
    out[0]=0;
    if(!bytes||count<648||count>4*1024*1024||std::memcmp(bytes,"IAAC",4)!=0||Get(bytes+4,4)!=18)return false;
    for(unsigned i=0;i<CheckpointLevelBytes;++i){out[i]=char(bytes[32+i]);if(!out[i])return i>0;}
    out[0]=0;return false;
}
// The local native loader supports the save layout of a session level only: the active level
// (game/active_level.h; TECH_COMMS until level_registry activates another session level from a
// verified CHSV), whose generated manifest is marked session (tools/level-manifest/policy.json).
inline bool SupportedCheckpoint(const uint8_t* bytes,unsigned count){
    char level[CheckpointLevelBytes]{};const auto& m=active_level::Manifest();
    return CheckpointLevel(bytes,count,level)&&m.session&&level_manifest::SameNativeName(m,level);
}
}
