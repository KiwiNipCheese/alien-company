#include "game/player_attack_target.h"
#include <cassert>
#include <cstdio>
#include <unordered_map>
using namespace aimp;
int main(){
    constexpr uintptr_t base=0x400000,b=0x200000,p=0x300000;
    PlayerAttackTarget t{b,p,12,1,0x700000,0x710000,{123,456}};
    std::unordered_map<uintptr_t,uint32_t> m;
    m[b]=m[p]=base+0xEF5D80;m[b+0x50]=12;m[p+0x50]=1;
    m[b+0x7C8]=t.link;m[p+0x7C8]=t.playerLink;
    m[b+0x54]=123;m[b+0x58]=456;m[b+0x33C]=m[p+0x33C]=1000;
    for(unsigned i=0;i<18;i++)m[base+0x1307A48+i*0xB0]=0;
    m[base+0x1307A48]=p;m[base+0x1307A48+0xB0]=b;
    m[p+0x31C]=0x600000;m[0x600048]=1;m[b+0x64]=0x610000;m[0x610004]=0;
    auto read=[&](uintptr_t a,uint32_t* out){auto i=m.find(a);if(i==m.end())return false;*out=i->second;return true;};
    auto valid=[&](){return ValidPlayerAttackTarget(base,t,read);};
    assert(valid());
    m[b+0x33C]=0;assert(!valid());m[b+0x33C]=1000;
    m[p+0x33C]=0;assert(!valid());m[p+0x33C]=1000;
    m[b+0x50]=13;assert(!valid());m[b+0x50]=12;
    m[b+0x58]=457;assert(!valid());m[b+0x58]=456;
    m[b+0x7C8]=t.playerLink;assert(!valid());m[b+0x7C8]=t.link;
    m[base+0x1307A48+2*0xB0]=b;assert(!valid());m[base+0x1307A48+2*0xB0]=0;
    m[base+0x1307A48]=0;assert(!valid());m[base+0x1307A48]=p;
    m[0x600048]=0;assert(!valid());m[0x600048]=1;
    m[0x610004]=2;assert(!valid());m[0x610004]=7;assert(!valid());m[0x610004]=0;
    m.erase(b+0x64);assert(!valid());m[b+0x64]=0x610000;
    auto original=t;t.body=p;assert(!valid());t=original;
    assert(PlayerAttackCaller(0x27DCF4));assert(PlayerAttackCaller(0x2DC35C));assert(PlayerAttackCaller(0x27DCF5));
    assert(!PlayerAttackCaller(0));assert(!PlayerAttackCaller(0xFFF));assert(PlayerAttackCaller(0x1000));
    assert(PlayerAttackCaller(0xD9EFFF));assert(!PlayerAttackCaller(0xD9F000));assert(!PlayerAttackCaller(0xFFFFFFFF));
    assert(PlayerAttackChoice(6,10,1,202));assert(!PlayerAttackChoice(8,10,2,202));
    assert(!PlayerAttackChoice(7,10,1,200));assert(!PlayerAttackChoice(10,10,1,202));
    assert(!PlayerAttackChoice(0,26,1,202));assert(!PlayerAttackChoice(0,0,1,202));
    assert(valid());
    assert(PlayerStruggleChoice(1,15,2,15,1,10));
    assert(!PlayerStruggleChoice(2,15,2,15,1,10));
    assert(!PlayerStruggleChoice(1,2,2,15,1,10));
    assert(!PlayerStruggleChoice(1,1,0,15,1,10));
    assert(!PlayerStruggleChoice(1,1,2,2,1,10));
    assert(!PlayerStruggleChoice(1,1,2,15,1,0));
    constexpr uintptr_t v=0x800000,a=0x900000,g=0xA00000,s=0xB00000,d=0xC00000;
    m[v]=base+0xEAE278;m[v+4]=b;m[v+0xD0]=a;m[v+0xD4]=6;m[v+0xB8]=g;m[v+0xBC]=d;
    m[a]=base+0xEF5D80;m[a+0x50]=6;m[a+0x33C]=1000;m[a+0x34B4]=s;
    m[a+0x64]=0x620000;m[0x620004]=2;
    assert(SupportedPlayerAttackAttacker(base,a,read));
    for(auto kind:{0u,1u,3u,7u}){m[0x620004]=kind;assert(!SupportedPlayerAttackAttacker(base,a,read));}
    m[0x620004]=2;
    m[g]=base+0xEAE1B8;m[g+4]=a;m[g+0x44]=b;m[g+0x48]=12;m[g+0xD8]=123;m[g+0xDC]=456;m[g+0x4C]=d;m[g+0xE0]=0;
    m[d+8]=1;m[d+0xC]=15;m[s]=base+0xECC390;m[s+0x818]=d;m[s+0x800]=10;
    auto setup=[&](){return ValidCloneVictimSetup(base,t,v,read);};
    assert(setup());
    m[0x620004]=1;assert(!setup());m[0x620004]=2;
    const uintptr_t badFields[]={v,v+4,v+0xD0,v+0xD4,v+0xB8,v+0xBC,a,a+0x50,a+0x33C,a+0x34B4,
        g,g+4,g+0x44,g+0x48,g+0xD8,g+0xDC,g+0x4C,d+8,d+0xC,s,s+0x818,s+0x800};
    for(auto field:badFields){const auto saved=m[field];m[field]=0;assert(!setup());m[field]=saved;assert(setup());}
    m[v+4]=p;assert(!setup());m[v+4]=b;
    m[d+8]=2;assert(!setup());m[d+8]=4;assert(!setup());m[d+8]=1;
    m[s+0x800]=26;assert(!setup());m[s+0x800]=10;
    m[g+0xE0]=10;assert(!setup());m[g+0xE0]=1;assert(!setup());m[g+0xE0]=0;
    m.erase(v+0xD4);assert(!setup());m[v+0xD4]=6;
    assert(setup());
    CloneBreakoutProof proof{v,a,6,{987,654},0};
    constexpr uintptr_t message=0xD00000;
    m[a+0x54]=987;m[a+0x58]=654;m[b+0x36C]=v;
    m[message]=a;m[message+4]=0;m[message+8]=0;
    auto release=[&](){return ValidBreakoutMessage(base,t,proof,b,message,read);};
    assert(release());
    m[0x620004]=1;assert(!release());m[0x620004]=2;
    assert(!ValidBreakoutMessage(base,t,proof,p,message,read));
    const uintptr_t releaseFields[]={a,a+0x50,a+0x54,a+0x58,a+0x33C,b+0x36C,v,v+4,v+0xD0,v+0xD4,message,message+4,message+8};
    for(auto field:releaseFields){auto saved=m[field];m.erase(field);assert(!release());m[field]=saved;assert(release());}
    m[message+4]=1;assert(!release());m[message+4]=256;assert(!release());m[message+4]=0;
    m[message+8]=1;assert(!release());m[message+8]=0;
    m[a+0x58]=655;assert(!release());m[a+0x58]=654;
    m[v]=base+0xEAE4B8;assert(!release());
    m[v+0x6C]=987;m[v+0x70]=654;m[v+0x78]=1;m[v+0x7C]=0;m[v+0x80]=0;
    auto camera=[&](){return ValidBreakoutCameraSetup(base,t,proof,v,read);};
    assert(camera());
    m[0x620004]=1;assert(!camera());m[0x620004]=2;
    const uintptr_t cameraFields[]={v,v+4,b+0x36C,v+0x6C,v+0x70,v+0x78,v+0x7C,v+0x80};
    for(auto field:cameraFields){auto saved=m[field];m.erase(field);assert(!camera());m[field]=saved;assert(camera());}
    m[v+0x78]=0;assert(!camera());m[v+0x78]=257;assert(!camera());m[v+0x78]=1;
    m[v+0x80]=1;assert(!camera());m[v+0x80]=0;
    m[v+4]=p;assert(!camera());m[v+4]=b;
    m[v+0x6C]=123;assert(!camera());m[v+0x6C]=987;
    m[v+4]=a;m[a+0x36C]=v;m[v+0x78]=0;m[v+0x6C]=123;m[v+0x70]=456;
    assert(camera());m[v+0x78]=1;assert(!camera());m[v+0x78]=0;
    m[a+0x33C]=0;assert(!camera());m[a+0x33C]=1000;
    puts("player attack: target, descriptor, successful-break payload/role and camera isolation guards PASS (no native execution)");
}
