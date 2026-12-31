#include "game/story_gates.h"
#include "game/story_gate_catalog.h"
#include "game/level_scripts.h"
#include "game/friend_acts.h"
#include "game/beat_relay.h"
#include "game/trigger_policy.h"
#include "game/entity_path.h"
#include "game/npc_position_native.h"
#include "game/alien_perception.h"
#include "game/character_spawn.h"
#include "core/config.h"
#include <windows.h>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <iterator>

namespace aimp { namespace {
namespace gc=story_gate_catalog;
uintptr_t base=0;
SRWLOCK lock=SRWLOCK_INIT;
struct Lock {Lock(){AcquireSRWLockExclusive(&lock);}~Lock(){ReleaseSRWLockExclusive(&lock);}};
bool Copy(uintptr_t at,void* out,size_t n){if(!at)return false;__try{std::memcpy(out,reinterpret_cast<const void*>(at),n);return true;}__except(EXCEPTION_EXECUTE_HANDLER){return false;}}
uint32_t Word(uintptr_t at){uint32_t v=0;Copy(at,&v,4);return v;}
bool Read(uintptr_t at,uint32_t* out){return Copy(at,out,4);}

struct Gate {
    uintptr_t entity=0;uint32_t generation=0;   // the resolved native entity of this row
    bool copy=false;                             // the current answer (hysteresis)
    uint32_t reads=0,retail=0,noCopy=0,bridged=0,noAnchor=0,hostAnswers=0,copyAnswers=0,flips=0,lastCopyMs=0;
    float hostDistance=-1,copyDistance=-1;
};
Gate gates[gc::Capacity];
uint32_t probes=0,resolved=0,unresolved=0;uintptr_t lastCopy=0;   // the copy body of the last answer (status only)
// Entities whose leaf matched a row but whose pair did not (another instance of the same id).
struct Miss {uintptr_t entity=0;uint32_t id=0,generation=0;};
Miss misses[16];unsigned missNext=0;
// The active level's table (level_scripts.h); the per-row state starts over when it changes (lock held).
const gc::Table* bound=nullptr;
const gc::Table& Rows(){
    const auto& t=level_scripts::Gates();
    if(&t!=bound){bound=&t;for(auto& g:gates)g=Gate{};for(auto& m:misses)m=Miss{};}
    return t;
}

int RowOf(const gc::Table& T,uintptr_t entity,uint32_t leaf){
    for(unsigned i=0;i<T.count;++i)if(gates[i].entity==entity&&gates[i].generation==CharacterSpawnGeneration()&&T.rows[i].leaf==leaf)return int(i);
    for(const auto& m:misses)if(m.entity==entity&&m.id==leaf&&m.generation==CharacterSpawnGeneration())return -1;
    bool candidate=false;for(unsigned i=0;i<T.count;++i)candidate|=T.rows[i].leaf==leaf;
    if(!candidate)return -1;
    entity_path::Path path;uint32_t pair[2]{};
    if(!entity_path::Capture(entity,Read,path)||!trigger_policy::PathPair(path.ids.data(),path.count,pair)){++unresolved;return -1;}
    for(unsigned i=0;i<T.count;++i)if(T.rows[i].leaf==pair[0]&&T.rows[i].parent==pair[1]){
        gates[i].entity=entity;gates[i].generation=CharacterSpawnGeneration();++resolved;return int(i);}
    misses[missNext++%std::size(misses)]={entity,leaf,CharacterSpawnGeneration()};return -1;
}
bool Position(uintptr_t body,float out[3]){
    return body&&Copy(body+0x70,out,12)&&std::isfinite(out[0])&&std::isfinite(out[1])&&std::isfinite(out[2]);
}
float Distance(const float a[3],const float b[3]){const float x=a[0]-b[0],y=a[1]-b[1],z=a[2]-b[2];return std::sqrt(x*x+y*y+z*z);}
// The authored NPC of an anchor pair among the live characters (the 18 native character slots).
uintptr_t Npc(const gc::Anchor& a){
    for(unsigned i=0;i<18;++i){
        const auto b=Word(base+0x1307A48+i*0xB0);
        if(b&&Word(b)==base+0xEF5D80&&Word(b+0x54)==a.leaf&&Word(b+0x58)==a.parent)return b;
    }
    return 0;
}
}  // namespace

bool StoryGatePlayer(uintptr_t entity,uintptr_t& body){
    body=0;if(!entity)return false;
    if(!base)base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    const auto leaf=Word(entity+0xC);
    const auto& active=level_scripts::Gates();
    // Axel's questions have a switch of their own ([net] friend_acts), the others [ownership] story_gate_copy.
    const bool axel=!std::strcmp(active.level,"HAB_AIRPORT");
    if(axel&&!friend_acts::On(BeatRelayFriendActs(),friend_acts::Axel))return false;
    bool candidate=false;for(unsigned i=0;i<active.count;++i)candidate|=active.rows[i].leaf==leaf;
    if(!candidate)return false;                  // every other VariableThePlayer: one compare per row
    Lock l;++probes;
    const auto& T=Rows();
    const int row=RowOf(T,entity,leaf);if(row<0)return false;
    auto& g=gates[row];++g.reads;
    if(!axel&&!Config::Get().ownershipStoryGateCopy){++g.retail;g.copy=false;return false;}
    uintptr_t copy=0;uint32_t generation=0;
    if(!AlienPerceptionNoticeCopy(copy,generation)||!copy){
        // While the copy is being placed (a correction, ~0.2 s) no NPC may select it, but the friend is still there: a gate
        // read once in that moment started the conversation without it (story_desk_client).
        if(!AlienPerceptionCopyBody(copy,generation)||!copy){++g.noCopy;g.copy=false;return false;}
        ++g.bridged;
    }
    lastCopy=copy;
    float hostAt[3]{},copyAt[3]{};
    const uintptr_t host=npc_position_native::NativePlayer(base,Read);
    const bool hostKnown=Position(host,hostAt);
    if(!Position(copy,copyAt)){++g.noCopy;g.copy=false;return false;}
    float dh=1e30f,dc=1e30f;bool anchor=false;
    for(unsigned a=0;a<T.rows[row].anchorCount&&a<2;++a){
        float at[3]{};if(!Position(Npc(T.rows[row].anchors[a]),at))continue;
        anchor=true;if(hostKnown)dh=(std::fmin)(dh,Distance(hostAt,at));dc=(std::fmin)(dc,Distance(copyAt,at));
    }
    if(!anchor){++g.noAnchor;g.copy=false;return false;}
    g.hostDistance=hostKnown?dh:-1;g.copyDistance=dc;
    const bool copyNearer=StoryGateCopyNearer(g.copy,dh,dc);
    if(copyNearer!=g.copy){g.copy=copyNearer;++g.flips;}
    if(!g.copy){++g.hostAnswers;return false;}
    ++g.copyAnswers;g.lastCopyMs=GetTickCount();body=copy;return true;
}

std::string StoryGatesJson(){
    std::string out;char row[512];
    Lock l;const auto now=GetTickCount();const auto& T=Rows();
    _snprintf_s(row,sizeof(row),_TRUNCATE,"{\"enabled\":%s,\"catalog\":%u,\"catalogLevel\":\"%s\",\"probes\":%u,\"resolved\":%u,\"unresolved\":%u,\"gates\":[",
        Config::Get().ownershipStoryGateCopy?"true":"false",T.count,T.level,probes,resolved,unresolved);
    out+=row;
    for(unsigned i=0;i<T.count;++i){const auto& g=gates[i];
        _snprintf_s(row,sizeof(row),_TRUNCATE,"%s{\"pair\":\"%08X:%08X\",\"name\":\"%s\",\"bound\":%s,\"copy\":%s,\"reads\":%u,\"retail\":%u,"
            "\"noCopy\":%u,\"bridged\":%u,\"noAnchor\":%u,\"hostAnswers\":%u,\"copyAnswers\":%u,\"flips\":%u,\"lastCopyAgeMs\":%d,\"hostDistance\":%.2f,\"copyDistance\":%.2f}",
            i?",":"",T.rows[i].leaf,T.rows[i].parent,T.rows[i].name,g.entity?"true":"false",g.copy?"true":"false",g.reads,g.retail,
            g.noCopy,g.bridged,g.noAnchor,g.hostAnswers,g.copyAnswers,g.flips,g.lastCopyMs?int(now-g.lastCopyMs):-1,g.hostDistance,g.copyDistance);
        out+=row;}
    // The gates' NPCs now: where they stand, their yaw (body+174) and how far it is from the bearing
    // atan2(dx, dz) toward the copy and the host's player (radians, wrapped; the twin scenario's facing).
    out+="],\"npcs\":[";
    float copyAt[3]{},hostAt[3]{};
    const bool copyKnown=lastCopy&&Word(lastCopy)==base+0xEF5D80&&Position(lastCopy,copyAt);
    const bool hostKnown=base&&Position(npc_position_native::NativePlayer(base,Read),hostAt);
    gc::Anchor seen[2*gc::Capacity]{};unsigned seenCount=0;
    for(unsigned i=0;i<T.count;++i)for(unsigned a=0;a<T.rows[i].anchorCount&&a<2;++a){
        const auto& an=T.rows[i].anchors[a];bool dup=false;
        for(unsigned k=0;k<seenCount;++k)dup|=seen[k].leaf==an.leaf&&seen[k].parent==an.parent;
        if(dup)continue;seen[seenCount++]=an;
        const auto body=base?Npc(an):0;float at[3]{},yaw=0;
        const bool present=Position(body,at)&&Copy(body+0x174,&yaw,4)&&std::isfinite(yaw);
        auto face=[&](const float* to,bool known){if(!present||!known)return 99.0f;
            float e=std::atan2(to[0]-at[0],to[2]-at[2])-yaw;e=std::remainder(e,6.2831853f);return e;};
        _snprintf_s(row,sizeof(row),_TRUNCATE,"%s{\"pair\":\"%08X:%08X\",\"present\":%s,\"root\":[%.3f,%.3f,%.3f],\"yaw\":%.4f,"
            "\"faceCopyRad\":%.3f,\"faceHostRad\":%.3f,\"copyDistance\":%.2f,\"hostDistance\":%.2f}",
            seenCount>1?",":"",an.leaf,an.parent,present?"true":"false",at[0],at[1],at[2],yaw,face(copyAt,copyKnown),face(hostAt,hostKnown),
            present&&copyKnown?Distance(at,copyAt):-1.0f,present&&hostKnown?Distance(at,hostAt):-1.0f);
        out+=row;}
    out+="]}";
    return out;
}
}  // namespace aimp
