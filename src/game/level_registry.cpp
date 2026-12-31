#include "game/level_registry.h"
#include "game/active_level.h"
#include "game/levels/registry.inc"
#include "net/load_wire.h"
#include <cstring>

namespace aimp::level_registry {
using level_manifest::Manifest;
level_manifest::Span<const Manifest*> All(){
    return {level_manifest::Generated,unsigned(sizeof(level_manifest::Generated)/sizeof(level_manifest::Generated[0]))};
}
const Manifest* FindByLevel(const char* level){
    if(!level)return nullptr;
    for(const auto* m:All())if(!std::strcmp(m->level,level))return m;
    return nullptr;
}
const Manifest* FindByNativeName(const char* name){
    for(const auto* m:All())if(level_manifest::SameNativeName(*m,name))return m;
    return nullptr;
}
const Manifest* FindByArchive(const level_manifest::Digest& archive){
    for(const auto* m:All())if(level_manifest::Accepts(*m,archive))return m;
    return nullptr;
}
const Manifest* FindByCanonical(const level_manifest::Digest& canonical){
    for(const auto* m:All())if(m->canonical==canonical)return m;
    return nullptr;
}
const Manifest* ForCheckpoint(const uint8_t* bytes,unsigned count){
    char name[load_wire::CheckpointLevelBytes]{};
    return load_wire::CheckpointLevel(bytes,count,name)?FindByNativeName(name):nullptr;
}
bool ActivateForCheckpoint(const uint8_t* bytes,unsigned count){
    const auto* m=ForCheckpoint(bytes,count);
    if(!m||!m->session)return false;
    return active_level::Activate(*m)&&&active_level::Manifest()==m;
}
}
