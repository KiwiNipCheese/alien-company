#pragma once
#include "game/door_catalog.h"
#include "game/npc_position_native.h"

namespace aimp::door_binding {
// Native ShortGuid.Combine (RVA4BF3D0), shared with the established authored
// Character resolver. The root marker participates exactly once in this hash.
constexpr uint32_t Combine(uint32_t a,uint32_t b){
    if(!b)return a;if(!a)return b;
    uint64_t value=uint64_t(a)|(uint64_t(b)<<32);
    value=~value+value*262144;value=(value^(value>>31))*21;
    value=(value^(value>>11))*65;return uint32_t((value>>22)^value);
}
constexpr uint32_t ParentHash(const entity_path::Path& path){
    if(path.count<2||path.count>path.Capacity)return 0;
    uint32_t value=path.ids[path.count-2];
    for(unsigned i=path.count-2;i>0;--i)value=Combine(path.ids[i-1],value);
    return value;
}
// Read-only existing storage. Never invokes the native virtual lookup's lazy
// construction fallback. Full path, type/interface and all structural words
// must survive a final reread before the caller can use this borrowed binding.
template<class Read> bool Resolve(uintptr_t base,const entity_path::Path& path,Read read,
        npc_position_native::LogicalBinding& out){
    out={};if(!base||door_catalog::Index(path)<0)return false;
    npc_position_native::Journal<Read> journal{read};
    const npc_position_native::Authored expected{path.ids[path.count-1],ParentHash(path),path};
    entity_path::Path resolved;npc_position_native::LogicalBinding binding;
    auto checked=[&](uintptr_t at,uint32_t* word){return journal(at,word);};
    if(!npc_position_native::Bind(base,expected.leaf,expected.parent,&expected,1,checked,resolved,&binding,0xDE04F0))return false;
    uint32_t type=0,interface=0;
    if(!journal(binding.entity+0x10,&type)||type!=0xAF6549BB||
       !journal(binding.entity+0x18,&interface)||interface!=base+0xDE0138||!journal.Recheck())return false;
    out=binding;return true;
}
}
