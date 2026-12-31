#pragma once
// Host-driven level transition of an admitted co-op session ([net] level_transition = carry).
// Pure; tools/test_load_channel.cpp (wire and the load channel's transition cycle).
//
// The host's CATHODE SwitchLevel reaches request_next_level 39A650 (game/level_exit_policy.h); the
// session guard holds it and the host announces the destination to the client:
//   Announce (host -> client, repeated until Accept or Refuse): the admitted cycle's nonces and
//            sequence, the destination's native level name as the host's level manager has it
//            ("Production\TECH_Hub") and its canonical COMMANDS.PAK digest (game/level_manifest.h).
//   Accept   (client -> host): this endpoint has the same level registered as a session level, its
//            installed archive maps to the same canonical digest, and it drains its admission now.
//   Refuse   (client -> host): it does not; the host ends the session as a refused level exit.
//   Request  (client -> host, repeated until an Announce): the client's own player took a level exit. Its game
//            has already locked it and faded to black, so a mere refusal would strand it there. `name` is
//            the destination, `exit` the SwitchLevel archetype instance that ran (its instance hash; 0 unknown),
//            `request` a serial; the host takes that exit as its own, then announces as above.
// After both sides retired the copy and every channel (load_channel.cpp Draining), the ordinary load
// barrier runs again with sequence+1 and the level identity (exe, module, canonical archive and a
// digest of level + canonical in place of the checkpoint digest), and its Commit makes both endpoints
// switch level natively instead of loading a CHSV.
//
// Mode (byte 128; [net] level_transition = image, the host's choice): 0 carry (above); 1 image: after
// the drain only the host switches (natively, alone), then serves the client a fresh in-memory image
// of its new world through the ordinary host-stays barrier (load_wire HostStays); the client re-arms
// for it with a new nonce instead of switching by itself.
//
// 2 state ([net] level_transition = state): as carry, both switch together, but the friend first takes over what a level keeps
// from the last one (net/level_state.h), and after both loads its world is compared with the host's. Alike: that was the only load.
// Different: both go on as with image, the friend from the level it is already in.
//
// Swap (byte 129, only with image): no level change. The level script replaces the host's player by another one (clothes,
// space suits: game/player_swap.h) after the drain, in the level both are in, which `name` and `archive` name; then the image.
// Value 2: a swap to the client, but the host loads its last save instead (game over, [net] host_death_rejoin). The image names
// the level that save is in, as any joining client's does.
// On a Request: the client's script replaced the client's player and the host's did not; the host opens such a cycle.
#include <array>
#include <cstdint>
#include <cstring>

namespace aimp::level_transition_wire {
using Digest=std::array<uint8_t,32>;
enum class Kind:uint8_t { Announce=1,Accept,Refuse,Request };
constexpr uint32_t Magic=0x31544C41; // ALT1
constexpr unsigned NameBytes=64;
constexpr unsigned Bytes=144;
struct Message {
    Kind kind=Kind::Announce;
    uint64_t hostNonce=0,clientNonce=0;
    uint32_t sequence=0;    // the admitted cycle the transition leaves
    uint32_t generation=0;  // the sender's CharacterSpawnGeneration (the peer's before-generation)
    Digest archive{};       // destination's canonical COMMANDS.PAK digest
    char name[NameBytes]{}; // destination's native level name, NUL-terminated
    bool state=false;       // both switch, the friend with the host's remembered state (never with image or swap)
    bool image=false;       // carried by image (the host switches alone, the client loads its image)
    bool swap=false;        // the same level with another player body
    bool reload=false;      // ... with the host's last save instead (only with swap)
    uint32_t exit=0,request=0; // Request only
    uint32_t world=0;          // Request only: the level the exit was taken in (real_level.h Id); 0 not known
};
inline void Put(uint8_t* p,uint64_t v,unsigned n){for(unsigned i=0;i<n;++i)p[i]=uint8_t(v>>(i*8));}
inline uint64_t Get(const uint8_t* p,unsigned n){uint64_t v=0;for(unsigned i=0;i<n;++i)v|=uint64_t(p[i])<<(i*8);return v;}
inline bool NameValid(const char (&name)[NameBytes]){
    for(unsigned i=0;i<NameBytes;++i){
        if(!name[i])return i>0;
        if(name[i]<0x20||name[i]>0x7E)return false;
    }
    return false;
}
inline bool Valid(const Message& m){
    if(m.kind<Kind::Announce||m.kind>Kind::Request||!m.hostNonce||!m.clientNonce||!m.sequence)return false;
    if(!NameValid(m.name))return false;
    if(m.kind==Kind::Request)return m.request!=0&&!m.image&&!m.state&&!m.reload;   // the host verifies the destination itself
    if(m.exit||m.request||m.world||(m.swap&&!m.image)||(m.reload&&!m.swap)||(m.state&&(m.image||m.swap)))return false;
    bool nonzero=false;for(auto b:m.archive)nonzero|=b!=0;
    return nonzero;
}
inline bool SetName(Message& m,const char* name){
    std::memset(m.name,0,sizeof(m.name));if(!name)return false;
    const size_t n=std::strlen(name);if(!n||n>=NameBytes)return false;
    std::memcpy(m.name,name,n);return NameValid(m.name);
}
inline bool Encode(const Message& m,uint8_t* out,unsigned capacity){
    if(!out||capacity<Bytes||!Valid(m))return false;std::memset(out,0,Bytes);
    Put(out,Magic,4);Put(out+4,1,2);out[6]=uint8_t(m.kind);
    Put(out+8,m.hostNonce,8);Put(out+16,m.clientNonce,8);Put(out+24,m.sequence,4);Put(out+28,m.generation,4);
    std::memcpy(out+32,m.archive.data(),32);std::memcpy(out+64,m.name,NameBytes);
    out[128]=m.image?1:m.state?2:0;out[129]=m.reload?2:m.swap?1:0;
    Put(out+132,m.exit,4);Put(out+136,m.request,4);Put(out+140,m.world,4);
    // out+130..131 reserved (zero).
    return true;
}
inline bool Decode(const uint8_t* in,unsigned size,Message& out){
    if(!in||size!=Bytes||Get(in,4)!=Magic||Get(in+4,2)!=1||in[7]||in[128]>2||in[129]>2)return false;
    for(unsigned i=130;i<Bytes;++i)if(in[i]&&i<132)return false;
    Message m;m.kind=Kind(in[6]);m.hostNonce=Get(in+8,8);m.clientNonce=Get(in+16,8);
    m.sequence=uint32_t(Get(in+24,4));m.generation=uint32_t(Get(in+28,4));m.image=in[128]==1;m.state=in[128]==2;m.swap=in[129]!=0;m.reload=in[129]==2;m.exit=uint32_t(Get(in+132,4));m.request=uint32_t(Get(in+136,4));m.world=uint32_t(Get(in+140,4));
    std::memcpy(m.archive.data(),in+32,32);std::memcpy(m.name,in+64,NameBytes);
    if(!Valid(m))return false;out=m;return true;
}
}
