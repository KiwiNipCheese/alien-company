#pragma once
#include <cctype>
#include <cstdint>
// Which level this game's world really is, and whether both games are in the same one. It happened: the host's game restored a
// picture of TECH_COMMS while entering TECH_HUB; both sides went by the plan (the active level's name), and they played on in
// two levels. So each side says every second which level its level manager has loaded, and the friend asks for the host's image as soon as
// two readings in a row say something else. Pure; tools/test_real_level.cpp. Used by load_channel.cpp WorldTick; wire: level_state.h Kind::World.
namespace aimp::real_level {
constexpr uint32_t EveryMs=1000;          // a word of 44 bytes from each side
constexpr uint32_t FreshMs=5000;          // older than this says nothing (a film, a pause, a load)
constexpr unsigned Readings=2;            // so many of the host's words in a row
constexpr unsigned RepairsMost=3;         // then it is the reading that is wrong, not the worlds: left alone, said in the log
constexpr uint32_t RepairsWithinMs=180000;
// The level by its generator id ("TECH_HUB"); 0: not known.
inline uint32_t Id(const char* level){
    if(!level||!*level)return 0;uint32_t h=2166136261u;for(;*level;++level){h^=uint8_t(std::toupper(uint8_t(*level)));h*=16777619u;}return h?h:1;}
struct Word {uint32_t world=0,active=0;};                 // the loaded world's level, and the level this side's tables are for
// Friend: the host's words against its own. Known and different in any way: the image puts it right (it activates the host's level, too).
inline bool Apart(const Word& host,const Word& here){
    if(!host.world||!here.world)return false;
    return host.world!=here.world||host.world!=host.active||here.world!=here.active;}
struct Watch {
    unsigned apart=0;uint32_t heardAt=0;bool heard=false;unsigned repairs=0;uint32_t firstRepair=0;
    // A word of the host has come. True: ask for its image now.
    bool Heard(const Word& host,const Word& here,uint32_t now){
        if(heard&&uint32_t(now-heardAt)>FreshMs)apart=0;
        heard=true;heardAt=now;apart=Apart(host,here)?apart+1:0;
        return apart>=Readings;}
    // Whether one more repair may be tried; counts it.
    bool Repair(uint32_t now){
        if(!repairs||uint32_t(now-firstRepair)>RepairsWithinMs){repairs=0;firstRepair=now;}
        apart=0;if(repairs>=RepairsMost)return false;++repairs;return true;}
    void NewCycle(){apart=0;heard=false;}                 // the repairs stay counted
};
}