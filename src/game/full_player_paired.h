#pragma once
#include <cstdint>
namespace aimp {
bool FullPlayerPairedInstall(uintptr_t base);
bool FullPlayerPairedOwnsAction(uintptr_t action,unsigned role);
// role0 victim setup/prompt, role1 attacker/mash, role2 paired breakout (either
// side), role3 victim cleanup, role4 victim breakout cleanup.
// Called only after full-copy generation/body/context identity was verified.
template<class Read> bool FullPlayerPairedAction(uintptr_t base,uintptr_t clone,
        uint32_t id,uintptr_t local,uintptr_t action,unsigned role,Read read){
    bool ok=true;
    auto word=[&](uintptr_t at){uint32_t v=0;if(!read(at,&v))ok=false;return v;};
    if(!clone||!local||clone==local||!id||!action||role>4)return false;
    if(word(clone)!=base+0xEF5D80||word(clone+0x50)!=id)return false;
    auto android=[&](uintptr_t body){
        if(!body||body==clone||body==local||word(body)!=base+0xEF5D80)return false;
        const auto profile=word(body+0x64);
        const auto kind=profile?word(profile+4):0;
        return (kind==2||kind==7)&&word(body+0x50)!=0;
    };
    auto pair=[&](uintptr_t stored,uintptr_t body){
        const auto a=word(stored),b=word(stored+4);
        return a&&b&&a==word(body+0x54)&&b==word(body+0x58);
    };
    const auto owner=word(action+4);
    if(!owner||word(owner+0x36C)!=action)return false;
    if(role==0||role==3){
        const auto other=word(action+0xD0);
        if(owner!=clone||word(action)!=base+0xEAE278||!android(other)||
           word(action+0xD4)!=word(other+0x50)||!pair(action+0xA8,other))return false;
        // The owning victim action remains current during prompt cleanup, but
        // its cached B8 partner can already have changed class in-place. Native
        // 25F578/25F521 do not dereference B8; do not require a live grab there.
        if(role==3)return ok;
        const auto paired=word(action+0xB8);
        return paired&&word(other+0x36C)==paired&&word(paired)==base+0xEAE1B8&&
            word(paired+4)==other&&word(paired+0x44)==clone&&word(paired+0x48)==id&&
            pair(paired+0xD8,clone)&&ok;
    }
    if(role==1)return word(action)==base+0xEAE1B8&&android(owner)&&
        word(action+0x44)==clone&&word(action+0x48)==id&&
        pair(action+0xD8,clone)&&ok;
    // +80: the break out of a floor Joe's grab (25A7A0, npc_paired_descriptor.h). The same setup 26E3F0 runs for it, the shared camera included.
    if(word(action)!=base+0xEAE4B8)return false;
    const bool victim=owner==clone;
    if(role==4&&!victim)return false;
    if((word(action+0x78)&0xFF)!=(victim?1u:0u))return false;
    if(!victim)return android(owner)&&pair(action+0x6C,clone)&&ok;
    // Resolve the partner by its current complete pair, never a remembered ID.
    unsigned matches=0;
    for(unsigned i=0;i<18;++i){
        const auto other=word(base+0x1307A48+i*0xB0);
        if(other&&android(other)&&pair(action+0x6C,other))++matches;
    }
    return matches==1&&ok;
}
}
