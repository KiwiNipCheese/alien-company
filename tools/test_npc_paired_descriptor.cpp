// Android paired-attack descriptor wire identity (src/game/npc_paired_descriptor.h).
// Host and client compute the key from their own selector tables; it must not
// include the padding byte +13 the native byte-wise copies carry from the heap.
#include "game/npc_paired_descriptor.h"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <map>
namespace {
using aimp::npc_paired_descriptor::AndroidKey;
constexpr uintptr_t Base=0x400000,Selector=0x10000,Table=0x20000,Context=0x30000;
std::map<uintptr_t,uint8_t> memory;
uint8_t Byte(uintptr_t at){const auto it=memory.find(at);return it==memory.end()?0:it->second;}
uint32_t Word(uintptr_t at){uint32_t v=0;for(unsigned i=0;i<4;++i)v|=uint32_t(Byte(at+i))<<(8*i);return v;}
void Put8(uintptr_t at,uint8_t v){memory[at]=v;}
void Put32(uintptr_t at,uint32_t v){for(unsigned i=0;i<4;++i)memory[at+i]=uint8_t(v>>(8*i));}
// Two authored descriptors: 0 (directions 0F) and 1 (variant 1, directions 0F).
void Setup(uint8_t pad0=0x00,uint8_t pad1=0x2A){
    memory.clear();
    Put32(Selector,uint32_t(Base+0xECC390));Put32(Selector+4,uint32_t(Context));Put8(Selector+0x800,2);
    Put32(Selector+0x818,uint32_t(Table));Put32(Selector+0x820,0xffffffffu);
    for(unsigned i=0;i<2;++i){const uintptr_t d=Table+i*0x74;
        Put32(d+8,1);Put32(d+12,0xF);Put8(d+0x10,uint8_t(i));Put8(d+0x11,0);Put8(d+0x12,0x0F);Put8(d+0x13,i?pad1:pad0);Put32(d+0x14,50);
        Put8(Selector+0x64+i*0x50,2);}
}
uint64_t Key(unsigned index,bool eligible=false){uintptr_t d=0;return AndroidKey(Base,Selector,index,d,eligible,Byte,Word);}
}
int main(){
    Setup(0x00,0x2A);const auto k0=Key(0),k1=Key(1);
    assert(k0&&k1&&k0!=k1);
    uintptr_t descriptor=0;assert(AndroidKey(Base,Selector,1,descriptor,false,Byte,Word)==k1&&descriptor==Table+0x74);
    // Live case: host +13=28, client +13=2A for the same authored descriptor 1.
    Setup(0x00,0x28);assert(Key(1)==k1&&Key(0)==k0);
    Setup(0xCD,0x00);assert(Key(0)==k0&&Key(1)==k1);
    // Every authored scalar still distinguishes the key.
    Setup();Put8(Table+0x74+0x12,0x0E);assert(Key(1)&&Key(1)!=k1);
    Setup();Put8(Table+0x74+0x10,7);assert(Key(1)!=k1);
    Setup();Put32(Table+0x74+0x14,51);assert(Key(1)!=k1);
    Setup();Put32(Table+0x74+12,0x7);assert(Key(1)&&Key(1)!=k1);
    // Eligibility gates the required key without changing its value.
    Setup();assert(Key(1,true)==k1);
    Setup();Put32(Selector+0x820,1);assert(!Key(1,true)&&Key(1)==k1);
    Setup();Put8(Selector+0x64+0x50,0);assert(!Key(1,true)&&Key(1)==k1);
    // The floor Joe's grab (kind 4) is sent too, and is another one than the grapple with the same scalars.
    Setup();Put32(Table+0x74+8,4);assert(Key(1)&&Key(1)!=k1&&Key(1,true)==Key(1));
    for(const uint32_t kind:{0u,3u,5u,6u}){Setup();Put32(Table+0x74+8,kind);assert(!Key(1)&&!aimp::npc_paired_descriptor::Holds(kind));}
    for(uint32_t species=0;species<10;++species)assert(aimp::npc_paired_descriptor::Android(species)==(species==2||species==7));
    // Not a descriptor this adapter replicates.
    // The finishing move (kind 2) is sent too, of the host only, and never taken for a grapple.
    {using namespace aimp::npc_paired_descriptor;Setup();Put32(Table+0x74+8,2);assert(Key(1)&&Key(1)!=k1&&Finishes(2)&&Holds(2)&&!Finishes(1)&&!Finishes(4));
    // It lies until the host watches; an end by itself waits for that, 4 s at most; a host that is not down is let go sooner.
    assert(FinishOver(true,true,false,0)&&!FinishOver(false,true,false,99999)&&!FinishOver(false,true,true,kFinishedMostMs-1)&&FinishOver(false,true,true,kFinishedMostMs));
    assert(!FinishOver(false,false,true,kFinishedFreeMs-1)&&FinishOver(false,false,true,kFinishedFreeMs)&&!FinishOver(false,false,false,99999));}
    Setup();Put32(Table+0x74+12,0xE);assert(!Key(1));
    Setup();Put8(Table+0x74+0x12,0);assert(!Key(1));
    Setup();Put32(Table+0x74+0x14,0);assert(!Key(1));
    Setup();assert(!Key(2));
    Setup();Put32(Selector,uint32_t(Base+0xECC330));assert(!Key(0));
    Setup();Put32(Selector+4,0);assert(!Key(0));
    Setup();Put8(Selector+0x800,26);assert(!Key(0));
    // The Alien's variant, chosen anew while it holds: every entry of its own table is the same grab, nothing else is.
    {using aimp::npc_paired_descriptor::AlienEntry;constexpr uint32_t Sel=0x50000,Tab=0x60000,Ent=0x70000;
     Put32(Sel,uint32_t(Base+0xECC330));Put32(Sel+0x1C0,Tab);Put32(Tab+4,Ent);Put32(Tab+8,17);for(unsigned i=0;i<17;++i)Put32(Ent+i*0x84+4,i);
     for(unsigned i=0;i<17;++i)assert(AlienEntry(Base,Sel,Ent+i*0x84,Word)==int(i));
     assert(AlienEntry(Base,Sel,Ent+17*0x84,Word)<0&&AlienEntry(Base,Sel,Ent+0x84+4,Word)<0&&AlienEntry(Base,Sel,Ent-0x84,Word)<0&&AlienEntry(Base,Sel,0,Word)<0);
     Put32(Ent+3*0x84+4,9);assert(AlienEntry(Base,Sel,Ent+3*0x84,Word)<0);
     Put32(Sel,uint32_t(Base+0xECC390));assert(AlienEntry(Base,Sel,Ent,Word)<0);assert(AlienEntry(Base,0,Ent,Word)<0);}
    {uintptr_t d=7;assert(!AndroidKey(Base,0,0,d,false,Byte,Word)&&d==0);}
    std::puts("npc_paired_descriptor: identity ignores heap padding +13, keeps authored kind/victims/variant/directions/weight PASS");
}
