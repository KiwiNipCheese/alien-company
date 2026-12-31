#pragma once
#include <cstdint>
namespace aimp::alien_lifecycle_policy {
enum class Mutation { Other,Spawn,Despawn };
// The537670 consumer tests the mask before OR, rather than always ORing it.
// Gate the complete native activation predicate, not just the spawn bit:
// clearing enabled bit1 can despawn even though mask2 is absent.
inline Mutation Classify(uint32_t before,uint32_t mask,bool set,uint32_t required,uint32_t forbidden){
    const auto after=set?((before&mask)?before:before|mask):before&~mask;
    if(before==after)return Mutation::Other;
    const auto spawned=[&](uint32_t f){return (f&required)==required&&!(f&forbidden);};
    const bool was=spawned(before),will=spawned(after);
    if((set&&(after&2)&&!(before&2))||(!was&&will))return Mutation::Spawn;
    return was&&!will?Mutation::Despawn:Mutation::Other;
}
inline bool AdmitRevision(uint64_t previousRevision,uint32_t previousIncarnation,bool previousPresent,
        uint64_t revision,uint32_t incarnation,bool present){
    if(!revision||(present&&!incarnation)||incarnation<previousIncarnation||revision<previousRevision)return false;
    return revision!=previousRevision||(incarnation==previousIncarnation&&present==previousPresent);
}
inline bool RetiredReadback(bool registryGone,bool cachedBodyPresent,uint32_t request,uint32_t flags,uint32_t lifecycle){
    return registryGone&&!cachedBodyPresent&&!request&&!(flags&2)&&lifecycle==5;
}
}
