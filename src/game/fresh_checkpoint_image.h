#pragma once
#include "net/load_wire.h"
#include <cstdint>
#include <cstring>
#include <vector>

// A host's fresh checkpoint: the retail world serializer's image of the live
// world (game/fresh_checkpoint.h) followed by the second MiB of the host's own
// CHSV file (the other levels' state, AI_MLS_TMP), exactly the 2 MiB layout the
// save worker writes (663BD0: 1 MiB image + 657D30 MLS). Pure helpers; no
// native calls. RVAs: retail AI.exe dde66521...
namespace aimp::fresh_checkpoint_image {
constexpr uint32_t ImageBytes=0x100000;      // [134EF84] header .. +1 MiB (IAAC v18)
constexpr uint32_t CheckpointBytes=0x200000; // a retail CHSV slot
// The serializer token written to header +0x240. It resolves to no entity, so
// 530A50 sends no 0x57 (no Checkpoint outputs, no disk save).
constexpr uint32_t Token[2]={0x524A4941u,0x4E494F4Au}; // "AIJR" "JOIN"
// Header +0x240: the token (Checkpoint entity) the image was saved by. The
// fresh image carries the host's restored one instead of the serializer token.
constexpr uint32_t TokenOffset=0x240;

// The 1 MiB image and the tail of the host's verified CHSV file. Refuses
// anything but a supported image of the active session level and a full 2 MiB slot.
// The file may name another level than the image: the second MiB is the other levels'
// state, and after a carried level transition the host's file still names the level it
// left while its live world (the image) is the active level.
inline bool Compose(const uint8_t* image,uint32_t imageSize,const std::vector<uint8_t>& file,std::vector<uint8_t>& out){
    out.clear();char fileLevel[load_wire::CheckpointLevelBytes]{};
    // A mission save (MSSVnn, the host's configured checkpoint) is the first MiB alone: so is the image then, as such a save itself is
    // served. It was refused here, and a friend of a host who started from one never got into the next level, nor back in.
    const bool mission=file.size()==ImageBytes;
    if(!image||imageSize!=ImageBytes||(file.size()!=CheckpointBytes&&!mission)||
       !load_wire::SupportedCheckpoint(image,imageSize)||!load_wire::CheckpointLevel(file.data(),unsigned(file.size()),fileLevel))return false;
    out.reserve(CheckpointBytes);
    out.insert(out.end(),image,image+ImageBytes);
    if(!mission)out.insert(out.end(),file.begin()+ImageBytes,file.end());
    return load_wire::SupportedCheckpoint(out.data(),unsigned(out.size()));
}

// The token the fresh image carries (header +0x240): the loader resolves it in the live level and
// sends that Checkpoint entity message 0x59 (the player's restore point); a token that names no
// entity of the level leaves the restoring client on the loading screen. The host's own image keeps
// the token of the checkpoint its world was restored from. That token is valid only while it names
// one of the live level's Checkpoint entities (the level controller's list +0x3C, each token what
// Checkpoint.trigger 1D8C10 sets through 8C3360). After a carried level transition (SwitchLevel,
// no checkpoint restored or taken) it still names the level left behind: then a Checkpoint of the
// live level stands in, the first of the controller's list.
// Message 0x59 also fires that Checkpoint's finished_loading, and a mission's own checkpoint plays its opening from there: a
// friend who joined a host in the space suit (mission 2, Checkpoint_camp_mish) got the opening's camera and never its end, one
// who joined the Torrens the whole of mission 1's. An image of a running world is what a save station writes, so it names a
// checkpoint that plays nothing: the restored one if it is a save station's, else the level's own Debug_save_point (the Global
// composite of every level has one, with no outputs; every image after a level change named it already).
// `checkpoints` holds the live level's
// tokens in list order (empty: the list was unreadable, the restored token is kept as before).
// Returns the chosen index into `checkpoints`, -1 for the restored token, -2 for none usable.
struct TokenPair {uint32_t v[2]{};};
constexpr uint32_t SaveTerminalLeaf=0x7FD2B983u,QuietLeaf=0x097DB420u;   // Save_Terminal/Checkpoint_1, Global/Debug_save_point
inline int ChooseToken(const uint32_t restored[2],const std::vector<TokenPair>& checkpoints,uint32_t out[2]){
    out[0]=out[1]=0;
    const bool haveRestored=restored[0]||restored[1];
    if(restored[0]!=SaveTerminalLeaf)for(size_t i=0;i<checkpoints.size();++i)if(checkpoints[i].v[0]==QuietLeaf){
        out[0]=checkpoints[i].v[0];out[1]=checkpoints[i].v[1];return int(i);}
    for(const auto& c:checkpoints)if(haveRestored&&c.v[0]==restored[0]&&c.v[1]==restored[1]){out[0]=restored[0];out[1]=restored[1];return -1;}
    for(size_t i=0;i<checkpoints.size();++i)if(checkpoints[i].v[0]||checkpoints[i].v[1]){
        out[0]=checkpoints[i].v[0];out[1]=checkpoints[i].v[1];return int(i);}
    if(checkpoints.empty()&&haveRestored){out[0]=restored[0];out[1]=restored[1];return -1;}
    return -2;
}

// The player's place in the image ([net] arrival_in_image). The player's Character record holds it once: 12 bytes position (body+70)
// and 4 bytes yaw (body+174), written at 92330 (the position through the current action's getter, 24A7C0 for one that stands or walks:
// the same body+70) and read back at 917A0, whose create request is made from it. Found by its own bytes
// in the used part of the image (header +1C bytes from +11DFC); anything but exactly one match leaves the image alone. The new
// place is written before 534230 stamps the header's hash. Re-checked by emulation on two dumps.
constexpr uint32_t BodyOffset=0x11DFC,UsedOffset=0x1C,PlaceBytes=16;
constexpr float PlaceLiftM=0.1f;   // above the navmesh floor, which may lie a few centimetres under the real one
inline unsigned FindPlace(const uint8_t* image,uint32_t bytes,uint32_t used,const uint8_t (&key)[PlaceBytes],uint32_t& at){
    at=0;if(!image||bytes<=BodyOffset||used>bytes-BodyOffset||used<PlaceBytes)return 0;
    const uint8_t* p=image+BodyOffset;const uint8_t* const last=p+used-PlaceBytes;unsigned found=0;
    while(p<=last&&(p=static_cast<const uint8_t*>(std::memchr(p,key[0],size_t(last-p)+1)))!=nullptr){
        if(!std::memcmp(p,key,PlaceBytes)){if(!found)at=uint32_t(p-image);if(++found>1)break;}
        ++p;}
    return found;
}

// The snapshot manager's temporary-entity list (manager+0x28: +8 count, +C
// array of strong handles; a handle's +C is the TemporaryEntity). The mod's
// own private TemporaryEntities (the copy's identity, the private hiding
// graphs) must not travel to a joining client: Keep returns the list without
// them, in order, for the duration of the serializer call. `excluded`
// receives how many were removed. A handle matches by value or by object.
struct Entry {uint32_t handle=0,object=0;};
inline unsigned Keep(const Entry* entries,unsigned count,const uint32_t* exclude,unsigned excludeCount,
                     std::vector<uint32_t>& keep,unsigned& excluded){
    keep.clear();excluded=0;
    for(unsigned i=0;i<count;++i){
        bool drop=false;
        for(unsigned k=0;k<excludeCount&&!drop;++k)
            drop=exclude[k]&&(entries[i].handle==exclude[k]||(entries[i].object&&entries[i].object==exclude[k]));
        if(drop)++excluded;else keep.push_back(entries[i].handle);
    }
    return unsigned(keep.size());
}

// The snapshot manager may serialize now (532040's own conditions): world
// state +B8 == 1, mode +A4 not a restore (3) or 4, no native checkpoint token
// pending (+80/+84). The save-allowed callback (+C0, 375DF0: world+8 byte
// +9D5D) is NOT required: an authored-checkpoint policy flag (written only
// by 371E80 when +9D5C is set, cleared with it by 371E60 at a level load; 0 in both
// connected CHSV01 host dumps and on a live twin host), while the serializer
// itself produces a verified image with it closed.
struct ManagerState {uint32_t mode=0,world=0,token[2]{};bool gate=true;};
inline const char* Blocked(const ManagerState& m){
    if(m.world!=1)return "world_not_running";
    if(m.mode==3||m.mode==4)return "snapshot_restore_in_progress";
    if(m.token[0]||m.token[1])return "native_checkpoint_pending";
    return nullptr;
}
}
