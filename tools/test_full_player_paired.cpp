#include "game/full_player_paired.h"
#include <cassert>
#include <cstdio>
#include <map>

namespace {
constexpr uintptr_t base=0x400000,clone=0x100000,local=0x200000,joe=0x300000;
constexpr uintptr_t victim=0x40000,attacker=0x50000,profile=0x60000;
struct Fixture {
    std::map<uintptr_t,uint32_t> m{
        {clone,base+0xEF5D80},{clone+0x50,10},{clone+0x54,11},{clone+0x58,12},
        {clone+0x36C,victim},{joe,base+0xEF5D80},{joe+0x50,3},
        {joe+0x54,21},{joe+0x58,22},{joe+0x64,profile},{profile+4,2},
        {joe+0x36C,attacker},{victim,base+0xEAE278},{victim+4,clone},
        {victim+0xD0,joe},{victim+0xD4,3},{victim+0xA8,21},{victim+0xAC,22},
        {victim+0xB8,attacker},{attacker,base+0xEAE1B8},{attacker+4,joe},
        {attacker+0x44,clone},{attacker+0x48,10},{attacker+0xD8,11},{attacker+0xDC,12}};
    bool Owns(uintptr_t action,unsigned role) {
        return aimp::FullPlayerPairedAction(base,clone,10,local,action,role,
            [&](uintptr_t at,uint32_t* out){
                const auto it=m.find(at);if(it==m.end())return false;
                *out=it->second;return true;
            });
    }
    void Break() {
        m[victim]=base+0xEAE4B8;m[victim+0x78]=1;m[victim+0x80]=0;
        m[victim+0x6C]=21;m[victim+0x70]=22;
        for(unsigned i=0;i<18;++i)m[base+0x1307A48+i*0xB0]=0;
        m[base+0x1307A48+17*0xB0]=joe;
    }
};
}
int main(){
    {
        Fixture f;
        assert(f.Owns(victim,0));assert(f.Owns(attacker,1));assert(f.Owns(victim,3));
        // Prompt setup must use the current complete pair, not a still-readable
        // cached action or a replacement actor carrying the same numeric ID.
        f.m[joe+0x36C]=attacker+0x100;assert(!f.Owns(victim,0));
        assert(f.Owns(victim,3));f.m[joe+0x36C]=attacker;
        f.m[victim+0xA8]=99;assert(!f.Owns(victim,0));assert(!f.Owns(victim,3));
        f.m[victim+0xA8]=21;f.m[attacker+0xDC]=99;
        assert(!f.Owns(victim,0));assert(!f.Owns(attacker,1));
    }
    {
        Fixture f;
        // Native cleanup owns the victim after the attacker's reusable action
        // changed class. B8 can be absent/unreadable and must not be followed.
        f.m[attacker]=base+0xEAE4B8;f.m.erase(victim+0xB8);
        assert(!f.Owns(victim,0));assert(f.Owns(victim,3));
        f.m[clone+0x33C]=0;assert(f.Owns(victim,3)); // Death is not stale identity.
        f.m[profile+4]=1;assert(!f.Owns(victim,3));f.m[profile+4]=2;
        f.m[joe+0x50]=4;assert(!f.Owns(victim,3));f.m[joe+0x50]=3;
        f.m[joe+0x58]=23;assert(!f.Owns(victim,3));f.m[joe+0x58]=22;
        f.m[clone+0x36C]=victim+0x100;assert(!f.Owns(victim,3));
        f.m[clone+0x36C]=victim;f.m[victim+4]=local;assert(!f.Owns(victim,3));
    }
    {
        Fixture f;f.Break();
        assert(f.Owns(victim,2));assert(f.Owns(victim,4));
        // The break out of a floor Joe's grab (+80) sets up and cleans up the same
        // shared local state as the ordinary one: both are the copy's.
        f.m[victim+0x80]=1;assert(f.Owns(victim,2));assert(f.Owns(victim,4));
        f.m[profile+4]=7;assert(f.Owns(victim,2));assert(f.Owns(victim,4)); // the heavy Android
        f.m[profile+4]=1;assert(!f.Owns(victim,4));f.m[profile+4]=2;
        f.m[base+0x1307A48+16*0xB0]=joe;assert(!f.Owns(victim,4));
        f.m[base+0x1307A48+16*0xB0]=0;
        f.m[victim+0x70]=23;assert(!f.Owns(victim,4));f.m[victim+0x70]=22;
        f.m[clone+0x50]=11;assert(!f.Owns(victim,4));f.m[clone+0x50]=10;
        f.m[clone+0x36C]=0;assert(!f.Owns(victim,4));f.m[clone+0x36C]=victim;
        f.m[victim+0x78]=0;assert(!f.Owns(victim,4));
        f.m[attacker]=base+0xEAE4B8;f.m[attacker+0x78]=0;f.m[attacker+0x80]=0;
        f.m[attacker+0x6C]=11;f.m[attacker+0x70]=12;
        assert(f.Owns(attacker,2));assert(!f.Owns(attacker,4));
    }
    {
        Fixture f;
        f.m[clone+0x54]=0;f.m[attacker+0xD8]=0;
        assert(!f.Owns(attacker,1));assert(!f.Owns(victim,0));
        f.m[victim+0xA8]=0;f.m[joe+0x54]=0;assert(!f.Owns(victim,3));
        f.Break();f.m[victim+0x6C]=0;assert(!f.Owns(victim,4));
        assert(!f.Owns(victim,5));
    }
    std::puts("paired-action identity, species and cleanup phase guards pass; no native gameplay exercised");
}
