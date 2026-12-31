#pragma once
#include <cstdint>

// A mission whose beginning belongs to the host alone: mission 1 (Torrens, M01_Pt01). Its save is made before anything plays, then
// the level's script runs two films (cutscene_00, cutscene_01; 3:40 unskipped) and the waking scene in the cryo pod: 10 s behind the
// eyelids and ANIM_WakingSequence's 18 s, all of it with the camera and the body in the script's hands. Until the player can walk:
//  - no image of this world goes to a joining friend. One taken before the first film has a friend loading while the host's world
//    halts; one taken in the waking scene (the 20 s of HostBusyWaitMs ran out 8 s too early)
//    restores the friend in the middle of it;
//  - the two games do not load that save together: both got the films, the host's session clock stood still, the friend's did not, and
//    after 45 s it gave up (bootstrap_native_admission_timeout). The host loads it alone and the
//    friend joins its world as any late friend does (load_channel.cpp OpeningLoadTick).
// The friend waits without a limit and is told why. Pure; tools/test_opening.cpp.
namespace aimp::opening {
// The Checkpoint entity whose finished_saving/finished_loading starts an opening (image header +0x240: leaf, parent).
struct Token {uint32_t leaf=0,parent=0;};
inline constexpr Token kOpenings[]={{0xBFBA3AD3u,0x2EE58F60u}};     // BSP_TORRENS MISSIONS_Torrens_1/M01_Pt01/CP_GameStart
constexpr bool Opens(uint32_t leaf,uint32_t parent){for(const auto& t:kOpenings)if(t.leaf==leaf&&t.parent==parent)return true;return false;}
constexpr unsigned TokenOffset=0x240;
// Of a save's bytes (any CHSV or MSSV): whether loading it plays an opening.
inline bool SaveOpens(const uint8_t* bytes,unsigned size){
    if(!bytes||size<TokenOffset+8||bytes[0]!='I'||bytes[1]!='A'||bytes[2]!='A'||bytes[3]!='C')return false;
    const auto word=[&](unsigned at){return uint32_t(bytes[at])|uint32_t(bytes[at+1])<<8|uint32_t(bytes[at+2])<<16|uint32_t(bytes[at+3])<<24;};
    return Opens(word(TokenOffset),word(TokenOffset+4));
}

constexpr uint32_t kFreeMs=4000;        // the player is its own again for this long: over (between the films it stays in the pod)
constexpr uint32_t kBusyCapMs=90000;    // running world, player still held: not for ever (the waking scene takes 28 s)
constexpr uint32_t kLoadCapMs=180000;   // ... and a world that never reports its load done
constexpr uint32_t kGapMs=5000;         // not asked for this long: what lies between is unknown, it counts for nothing
struct World {uint32_t leaf=0,parent=0;bool young=false;};    // young: this world has only just come, a New Game's save is still to be made
struct In {
    uint32_t now=0,generation=0;
    World world;
    // The level still loads. Its player is there seconds before the script runs, and nothing holds it yet: those seconds counted as
    // free, the opening was over before its first film, and the image went out between the two.
    bool loading=false;
    bool stands=false;                  // a film or the pause menu halts it
    bool busy=false;                    // the player is in a scene's hands (join_arrival.h JoinArrivalHostBusy)
};
struct Policy {
    uint32_t generation=0,last=0,freeSince=0,busyMs=0,loadMs=0;
    bool pending=false,over=false,isFree=false;
    const char* state="none";
    // True while no friend may be let into this world.
    bool Step(const In& in){
        if(in.generation!=generation){*this=Policy{};generation=in.generation;last=in.now;}
        const uint32_t since=in.now-last;last=in.now;
        if(!generation||generation==UINT32_MAX){state="none";return false;}
        if(over)return false;
        if(!pending&&!Opens(in.world.leaf,in.world.parent)){state=in.world.young?"young_world":"none";return in.world.young;}
        pending=true;
        if(since>kGapMs)isFree=false;
        if(in.loading){
            isFree=false;if(since<=kGapMs)loadMs+=since;
            if(loadMs>=kLoadCapMs){over=true;state="over_waited_long_enough";return false;}
            state="loading";return true;}
        if(in.stands){isFree=false;state="world_stands";return true;}
        if(in.busy){
            isFree=false;if(since<=kGapMs)busyMs+=since;
            if(busyMs>=kBusyCapMs){over=true;state="over_waited_long_enough";return false;}
            state="scene";return true;}
        if(!isFree){isFree=true;freeSince=in.now;}
        if(in.now-freeSince>=kFreeMs){over=true;state="over_player_free";return false;}
        state="player_free_a_moment";return true;
    }
};
}
