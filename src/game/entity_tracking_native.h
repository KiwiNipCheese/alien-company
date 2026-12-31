#pragma once
#include "game/npc_position_native.h"
#include <algorithm>
#include <array>
#include <cstdint>
#include <limits>

namespace aimp::entity_tracking_native {
constexpr unsigned Capacity=18;
constexpr uintptr_t RegistryRva=0x1307A48,RegistryStride=0xB0,CharacterVtableRva=0xEF5D80;
struct Identity {
    uintptr_t entry=0,body=0,profile=0,link=0;
    uint32_t id=0,kind=0,generation=0;
};
inline bool Same(const Identity& a,const Identity& b){
    return a.entry==b.entry&&a.body==b.body&&a.profile==b.profile&&a.link==b.link&&
        a.id==b.id&&a.kind==b.kind&&a.generation==b.generation;
}
struct Snapshot {
    std::array<Identity,Capacity> actors{};
    unsigned count=0;
    uintptr_t player=0;
    uint32_t generation=0;
};
template<class Read> bool ReadBody(uintptr_t base,uintptr_t body,Read read,Identity& out){
    uint32_t vt=0,id=0,profile=0,kind=0,link=0;
    if(!body||body>0xfffff833u||!read(body,&vt)||vt!=base+CharacterVtableRva||
       !read(body+0x50,&id)||!id||!read(body+0x64,&profile)||!profile||
       profile>0xfffffff7u||!read(profile+4,&kind)||!read(body+0x7C8,&link)||!link)return false;
    out.body=body;out.id=id;out.profile=profile;out.kind=kind;out.link=link;return true;
}
// Marker discovery only: never scans the heap or calls a native constructor.
// The exact local player comes from the native manager, never camera proximity.
template<class Read,class Generation> bool Capture(uintptr_t base,Read read,Generation current,Snapshot& out){
    out={};const auto generation=current();
    if(!generation||!base||base>0xffffffffu-(RegistryRva+Capacity*RegistryStride))return false;
    npc_position_native::Journal<Read> journal{read};
    auto stable=[&](uintptr_t at,uint32_t* value){return journal(at,value);};
    const auto player=npc_position_native::NativePlayer(base,stable);
    Identity local;if(!ReadBody(base,player,stable,local))return false;
    Snapshot captured;captured.player=player;captured.generation=generation;
    for(unsigned i=0;i<Capacity;++i){
        const auto entry=base+RegistryRva+i*RegistryStride;uint32_t body=0;
        if(!stable(entry,&body))return false;if(!body)continue;
        Identity actor;actor.entry=entry;actor.generation=generation;
        if(!ReadBody(base,body,stable,actor))return false;
        for(unsigned k=0;k<captured.count;++k)
            if(captured.actors[k].body==body||captured.actors[k].id==actor.id)return false;
        captured.actors[captured.count++]=actor;
    }
    if(current()!=generation||!journal.Recheck()||current()!=generation)return false;
    out=captured;return true;
}
template<class Read,class Generation> bool Current(uintptr_t base,const Identity& expected,Read read,Generation current){
    if(!expected.generation||current()!=expected.generation)return false;
    uint32_t body=0;Identity actual;actual.entry=expected.entry;actual.generation=expected.generation;
    return read(expected.entry,&body)&&body==expected.body&&ReadBody(base,body,read,actual)&&
        Same(actual,expected)&&current()==expected.generation;
}
// Explicit diagnostic sweeps also respect their requested address window even
// when VirtualQuery returns a region extending far beyond that window.
inline bool ScanIntersection(uintptr_t first,uintptr_t last,uintptr_t region,size_t size,
                             uintptr_t& begin,uintptr_t& end){
    begin=end=0;
    if(first>=last||!size||size>std::numeric_limits<uintptr_t>::max()-region)return false;
    const auto low=(std::max)(first,region),high=(std::min)(last,region+size);
    if(low>std::numeric_limits<uintptr_t>::max()-3)return false;
    const auto aligned=(low+3)&~uintptr_t(3);
    if(aligned>=high||high-aligned<4)return false;
    begin=aligned;end=high;return true;
}
}
