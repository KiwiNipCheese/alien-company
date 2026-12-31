#pragma once
#include <array>
#include <cstdint>

namespace aimp::entity_path {
// Native CATHODE entity+8 is a strong parent allocation, whose +C resolves
// the parent entity. +C of each entity is its authored node ID; +10 is type.
// Preserve the complete ordered hierarchy. Neither a pointer nor a summed
// ShortGuid is an object identity. A path still needs a matching level manifest.
struct Path {static constexpr unsigned Capacity=64;unsigned count=0;std::array<uint32_t,Capacity> ids{};};
template<class Read> bool Capture(uintptr_t entity,Read read,Path& out) {
    out={};
    struct Node {uintptr_t entity;uint32_t vtable,id,parent,resolved;};
    std::array<Node,Path::Capacity> nodes{};unsigned count=0;
    while(entity){
        if(count==nodes.size())return false;
        for(unsigned i=0;i<count;++i)if(nodes[i].entity==entity)return false;
        Node n{};n.entity=entity;
        if(!read(entity,&n.vtable)||!n.vtable||!read(entity+0xC,&n.id)||!n.id||
           !read(entity+8,&n.parent))return false;
        if(n.parent && (!read(uintptr_t(n.parent)+0xC,&n.resolved)||!n.resolved))return false;
        nodes[count++]=n;entity=n.resolved;
    }
    // Root of the ordinary level hierarchy, verified in native captures and
    // CathodeLib ShortGuid.InstanceGuid. Other roots are deliberately refused.
    if(!count || nodes[count-1].id!=1257266174u)return false;
    for(unsigned i=0;i<count;++i){
        const auto& n=nodes[i];uint32_t vt=0,id=0,parent=0,resolved=0;
        if(!read(n.entity,&vt)||vt!=n.vtable||!read(n.entity+0xC,&id)||id!=n.id||
           !read(n.entity+8,&parent)||parent!=n.parent||
           (parent&&(!read(uintptr_t(parent)+0xC,&resolved)||resolved!=n.resolved)))return false;
    }
    out.count=count;for(unsigned i=0;i<count;++i)out.ids[i]=nodes[count-i-1].id;
    return true;
}
}
