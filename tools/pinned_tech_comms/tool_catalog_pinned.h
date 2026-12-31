#pragma once
// FROZEN copy of the hand-pinned TECH_COMMS table this file replaced, kept only for
// tools/test_level_manifest.cpp, which asserts the generated TECH_COMMS manifest reproduces it byte for byte.
#include "game/entity_path.h"
namespace aimp::pinned::tool_catalog {
// Explicit HACKING=5 overrides in the retail TECH_COMMS graph. Definitions
// removed by DeleteHacking are not inferred to be instantiated tool stations.
inline constexpr unsigned Count=2;
struct Entry {entity_path::Path package;uint32_t side;};
inline constexpr Entry Entries[Count]={
    {{5,{0x4AF05BFE,0x2A690B1C,0x729B5F5C,0x27BB55E5,0xC26866C0}},0xFC88C96B},
    {{5,{0x4AF05BFE,0x2A690B1C,0xD8A40C3B,0x9315E9DC,0xA5ACEE4A}},0x22032089}
};
enum class Node {Door,PackageLock,MechanismLock,Hacking,All};
inline entity_path::Path Path(unsigned index,Node node){
    if(index>=Count)return {};auto p=Entries[index].package;
    if(node==Node::Door)p.ids[p.count++]=0x11C160BD;
    else if(node==Node::PackageLock)p.ids[p.count++]=0x2DFF01B2;
    else {p.ids[p.count++]=Entries[index].side;
        if(node==Node::MechanismLock)p.ids[p.count++]=0x09DE34AE;
        else {p.ids[p.count++]=0x97A08BEC;p.ids[p.count++]=node==Node::Hacking?0xBD35EB16:0xF6338908;}}
    return p;
}
inline int Index(const entity_path::Path& p,Node node){for(unsigned i=0;i<Count;++i){const auto expected=Path(i,node);
    if(p.count==expected.count&&p.ids==expected.ids)return int(i);}return -1;}
}
