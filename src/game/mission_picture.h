#pragma once
#include <cctype>
#include <cstdint>
#include <cstring>
// The game's picture of the last visit ("mission level save", AI_MLS.TMP). Leaving the active mission level through a checkpoint of type 3
// (a lift) the game keeps one picture of the world; entering the active mission level it restores that picture instead of starting the
// level (37CD00 writes, 38CAE0 reads, at 3DC975/3DC982 of every level load). It never asks WHICH level the picture shows. Only a
// mission's start checkpoint (type 2, 1D8F23) throws an old one away; a mission that has none (TECH_HUB, 7.2: only
// SetAsActiveMissionLevel) becomes the active level over a picture of the level before. Entering it again then restores the wrong level:
// The host went to TECH_HUB and stood in the lift of TECH_COMMS. And as long as the marked save stays in the
// buffer (+29A), 37CD00 puts the same picture down again at every change.
// So right before a switch: if the picture that would be restored shows another level than the one entered, there is no active mission level
// for this load (+C44 = 0, +B38/+B3C = 0) and the level starts as at any other visit; its own script makes it the active one again.
// Pure; tools/test_mission_picture.cpp. Native side: level_state_native.cpp PictureAtSwitch.
namespace aimp::mission_picture {
struct Facts {
    bool aimed=false;                     // the level entered is the active mission level (+C44): 38CAE0 would restore
    bool marked=false;const char* markedLevel="";    // the save in the buffer is one (+29A): 37CD00 makes it the picture in this load
    bool kept=false;const char* keptLevel="";        // +B38/+B3C, and the level in the file with that hash ("" unreadable)
    const char* entered="";
};
inline bool SameLevel(const char* a,const char* b){
    const auto tail=[](const char* s){const char* t=s?s:"";for(const char* p=t;*p;++p)if(*p=='\\'||*p=='/')t=p+1;return t;};
    a=tail(a);b=tail(b);for(;*a&&*b;++a,++b)if(std::toupper(uint8_t(*a))!=std::toupper(uint8_t(*b)))return false;return !*a&&!*b;}
enum class Verdict:uint8_t { None,Restores,Foreign,Unreadable };
inline const char* Name(Verdict v){static const char* const n[]={"none","restores","foreign","unreadable"};return n[unsigned(v)<4?unsigned(v):0];}
// Not of the entered level, or not readable: the game would restore the wrong level, or stand in its error dialog (save manager state 26,
// 38CC53) until somebody answers it. Neither is ever asked for.
inline bool Drops(Verdict v){return v==Verdict::Foreign||v==Verdict::Unreadable;}
inline Verdict Judge(const Facts& f){
    if(!f.aimed||(!f.marked&&!f.kept))return Verdict::None;
    const char* shows=f.marked?f.markedLevel:f.keptLevel;       // the marked one replaces the kept one before anything is read
    if(!shows||!*shows)return Verdict::Unreadable;
    return SameLevel(shows,f.entered)?Verdict::Restores:Verdict::Foreign;}
}