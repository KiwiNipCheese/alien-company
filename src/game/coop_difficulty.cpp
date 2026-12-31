#include "game/coop_difficulty.h"
#include "game/coop_difficulty_policy.h"
#include "core/config.h"
#include "core/log.h"
#include <windows.h>
#include <cstdio>
#include <cstring>

namespace aimp { namespace {
namespace cd=coop_difficulty;
uintptr_t image=0;
bool Copy(uintptr_t at,void* out,size_t n){if(!at)return false;__try{std::memcpy(out,reinterpret_cast<const void*>(at),n);return true;}__except(EXCEPTION_EXECUTE_HANDLER){return false;}}
bool Put(uintptr_t at,const void* in,size_t n){if(!at)return false;__try{std::memcpy(reinterpret_cast<void*>(at),in,n);return true;}__except(EXCEPTION_EXECUTE_HANDLER){return false;}}
uint32_t Word(uintptr_t at){uint32_t v=0;Copy(at,&v,4);return v;}
// The game's own values of one set, and where they stand.
struct Set {uintptr_t at=0,rows[cd::kRowsMax]{};float alien[cd::kAlien]{},npc[cd::kRowsMax][cd::kNpc]{};};
Set sets[cd::kSets];unsigned rowCount=0,current=0;uintptr_t table=0;int applied=0;   // applied: the level that is written now
const char* state="off";unsigned changes=0;uint32_t nextLook=0;float shown[4]{};     // Joe's blow, what a Joe takes, menaces, search radius
bool ReadSets(uintptr_t at){
    const auto array=Word(at+8);if(!array||Word(at+0xC)!=cd::kSets||Word(at+0x24)>=cd::kSets)return false;
    unsigned count=0;
    for(unsigned s=0;s<cd::kSets;++s){auto& set=sets[s];set={};set.at=Word(array+4*s);
        if(!Copy(set.at,set.alien,sizeof(set.alien))||!cd::PlausibleAlien(set.alien))return false;
        const auto rows=Word(set.at+0x6C),n=Word(set.at+0x70);if(!rows||!n||n>cd::kRowsMax||(s&&n!=count))return false;count=n;
        for(unsigned r=0;r<n;++r){set.rows[r]=Word(rows+4*r);if(!Copy(set.rows[r],set.npc[r],sizeof(set.npc[r]))||!cd::PlausibleRow(set.npc[r]))return false;}}
    rowCount=count;table=at;current=Word(at+0x24);return true;
}
bool Standing(){return table&&Word(Word(image+0x12F0C88)+0x88)==table&&Word(Word(table+8)+4*current)==sets[current].at;}
void Write(float steps){
    const auto& set=sets[current];float alien[cd::kAlien];
    for(unsigned i=0;i<cd::kAlien;++i)alien[i]=cd::Harder(current,steps,[&](unsigned s){return sets[s].alien[i];});
    Put(set.at,alien,sizeof(alien));
    for(unsigned r=0;r<rowCount;++r){float row[cd::kNpc];
        for(unsigned i=0;i<cd::kNpc;++i)row[i]=cd::Harder(current,steps,[&](unsigned s){return sets[s].npc[r][i];});
        Put(set.rows[r],row,sizeof(row));if(r==1){shown[0]=row[cd::kDealt];shown[1]=row[cd::kReceived];}}
    shown[2]=alien[13];shown[3]=alien[3];
}
void Back(const char* why){
    if(!applied)return;
    // The old table may be gone with its world: then so is what was written into it.
    if(Standing()){Write(0);AIMP_INFO("difficulty for two: the game's own values are back (%s)",why);}
    applied=0;state=why;++changes;
}
}
void CoopDifficultyPhase(uintptr_t base,bool friendPlays){
    image=base;const int level=Config::Get().coopDifficulty;if(!level&&!applied)return;
    const auto now=GetTickCount();if(int32_t(now-nextLook)<0)return;nextLook=now+500;
    const int want=friendPlays?level:0;
    if(applied&&(!Standing()||Word(table+0x24)!=current))Back("another_difficulty_or_world");
    if(!want){Back(level?"no_friend":"off");if(level)state="waits_for_a_friend";return;}
    if(applied==want)return;
    if(!applied){const auto at=Word(Word(base+0x12F0C88)+0x88);if(!at||!ReadSets(at)){state="table_not_understood";return;}}
    Write(cd::Steps(want));applied=want;state="harder";++changes;
    AIMP_INFO("difficulty for two: level %d on the game's set %u: a Joe's blow x%.2f -> x%.2f, what a Joe takes x%.2f -> x%.2f, the Alien's menaces before it withdraws %+.1f -> %+.1f, its search distance %+.1f -> %+.1f m",
        want,current,sets[current].npc[1][cd::kDealt],shown[0],sets[current].npc[1][cd::kReceived],shown[1],sets[current].alien[13],shown[2],sets[current].alien[3],shown[3]);
}
std::string CoopDifficultyJson(){
    char out[320];std::snprintf(out,sizeof(out),"{\"level\":%d,\"applied\":%d,\"state\":\"%s\",\"set\":%u,\"rows\":%u,\"changes\":%u,\"joeDeals\":%.3f,\"joeTakes\":%.3f,\"menaces\":%.2f,\"searchM\":%.2f}",
        Config::Get().coopDifficulty,applied,state,current,rowCount,changes,shown[0],shown[1],shown[2],shown[3]);
    return out;
}
}
