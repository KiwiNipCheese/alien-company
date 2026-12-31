#include "game/door_binding.h"
#include <cassert>
#include <cstdio>
#include <unordered_map>
using namespace aimp;
struct Fixture {
    static constexpr uint32_t base=0x400000,entity=0x7000,allocation=0x6200;
    std::unordered_map<uintptr_t,uint32_t> memory;
    entity_path::Path path;
    explicit Fixture(const entity_path::Path& value):path(value){
        memory[base+0x1354678]=0x1000;memory[0x1000]=0x2000;memory[0x2008]=3;memory[0x200C]=0x3000;
        for(unsigned i=0;i<3;++i){memory[0x3000+i*8]=0x4000+i*0x100;memory[0x3004+i*8]=i==0?0:(i==1?door_binding::ParentHash(path):0xffffffff);}
        memory[0x410C]=0x5000;memory[base+0xFE1D2C+12]=base+0x561EF0;
        memory[0x502C]=0x6000;memory[0x6008]=1;memory[0x600C]=0x6100;memory[0x6100]=allocation;memory[allocation+12]=entity;
        for(unsigned i=0;i<path.count;++i){
            const auto node=Node(i);memory[node]=base+(i?0xFE1D2C:0xDE04F0);memory[node+12]=path.ids[path.count-i-1];
            const auto ref=i+1==path.count?0:0x200000+i*0x20;memory[node+8]=ref;if(ref)memory[ref+12]=Node(i+1);
        }
        memory[entity+0x10]=0xAF6549BB;memory[entity+0x18]=base+0xDE0138;
    }
    static uint32_t Node(unsigned i){return i==0?entity:(i==1?0x5000:0x100000+i*0x1000);}
    bool Read(uintptr_t at,uint32_t* out){const auto p=memory.find(at);if(p==memory.end())return false;*out=p->second;return true;}
    bool Resolve(npc_position_native::LogicalBinding& out){return door_binding::Resolve(base,path,[&](uintptr_t at,uint32_t* out){return Read(at,out);},out);}
};
int main(){
    constexpr entity_path::Path checkpoint{6,{0x4AF05BFE,0x2A690B1C,0x729B5F5C,0xEFB85693,0xB4A90731,0x11C160BD}};
    constexpr entity_path::Path joe{6,{0x4AF05BFE,0x7560F209,0x6B437243,0x03B98110,0x1571CE30,0xB360341C}};
    static_assert(door_binding::ParentHash(checkpoint)==0xCE06491E); // An exact map key.
    static_assert(door_binding::ParentHash(joe)==0x8065D711); // Independent existing Character proof.
    for(const auto& path:door_catalog::Paths()){Fixture f(path);npc_position_native::LogicalBinding out;
        assert(f.Resolve(out)&&out.entity==f.entity&&out.allocation==f.allocation);
    }
    unsigned failures=0;
    for(unsigned scenario=0;scenario<15;++scenario){
        Fixture f(checkpoint);npc_position_native::LogicalBinding out{123,456};
        if(scenario==0)f.memory[0x300C]^=1; // Missing parent map key.
        if(scenario==1)f.memory[0x3004]=door_binding::ParentHash(checkpoint); // Duplicate key.
        if(scenario==2)f.memory[0x6008]=513; // Child budget.
        if(scenario==3){f.memory[0x6008]=2;f.memory[0x6104]=f.allocation;} // Duplicate leaf.
        if(scenario==4)f.memory[f.entity]=f.base+0xDD08D8; // Character is not Door.
        if(scenario==5)f.memory[f.entity+0x18]=f.base+0xDE0139;
        if(scenario==6)f.memory[f.entity+0x10]=0xAF6549BA;
        if(scenario==7)f.memory[f.Node(3)+12]^=1; // Hash match is not full identity.
        if(scenario==8)f.memory[f.Node(5)+8]=0x200000; // Parent cycle.
        if(scenario==9)f.memory[f.base+0xFE1D2C+12]=0; // Unknown lazy lookup contract.
        if(scenario==10)f.memory[f.entity+12]^=1;
        if(scenario==11)f.memory[f.Node(1)]=f.base+0xFE1D2D;
        if(scenario==12)f.memory[0x2008]=500001;
        if(scenario==13)f.path.ids[0]^=1; // Not allowlisted.
        if(scenario==14)f.memory[f.allocation+12]=0; // Streamed out.
        assert(!f.Resolve(out)&&!out.entity&&!out.allocation);++failures;
    }
    for(uintptr_t changed:{uintptr_t(0x620C),uintptr_t(0x7018),uintptr_t(0x10200C)}){
        Fixture f(checkpoint);npc_position_native::LogicalBinding out{123,456};unsigned reads=0;
        const auto read=[&](uintptr_t at,uint32_t* out){if(!f.Read(at,out))return false;if(at==changed&&++reads==2)*out^=1;return true;};
        assert(!door_binding::Resolve(f.base,f.path,read,out)&&!out.entity&&!out.allocation);++failures;
    }
    { // Default Character binder remains strict when another caller asks for Door.
        Fixture f(checkpoint);npc_position_native::Authored expected{checkpoint.ids[5],door_binding::ParentHash(checkpoint),checkpoint};
        entity_path::Path out;npc_position_native::LogicalBinding binding;
        assert(!npc_position_native::Bind(f.base,expected.leaf,expected.parent,&expected,1,[&](uintptr_t a,uint32_t* v){return f.Read(a,v);},out,&binding));
    }
    { // The prior entity remains readable, but only the new map child binds.
        Fixture f(checkpoint);npc_position_native::LogicalBinding before,after;assert(f.Resolve(before));
        for(auto offset:{0u,8u,12u,16u,24u})f.memory[0x7200+offset]=f.memory[f.entity+offset];
        f.memory[0x630C]=0x7200;f.memory[0x6100]=0x6300;
        assert(f.Resolve(after)&&after.entity==0x7200&&after.allocation==0x6300);
        assert(after.entity!=before.entity&&after.allocation!=before.allocation&&f.memory[f.entity]==f.base+0xDE04F0);
    }
    std::printf("door binding: all 96 full paths, native hash proof, %u structural refusals, Character default isolation and fresh map replacement PASS (read-only fixture)\n",failures);
}
