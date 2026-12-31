// Host Joes against the client's copy (src/game/npc_copy_kill.h): the kill-mode
// revert 310DE0 skips for a non-local player, the kill->grapple substitute at
// 2D63D0 and the grapple-clock stamp 26DA90 skips. Values from the host CHSV01
// dump: Joe 3's ten descriptors,
// threshold 80, the copy's script pair B222F72F:A1A0000A.
#include "game/npc_copy_kill.h"
#include "game/npc_paired_descriptor.h"
#include <cassert>
#include <cstdio>
#include <map>
namespace {
namespace ck=aimp::npc_copy_kill;
constexpr uintptr_t Base=0x400000,Selector=0x10000,Table=0x20000,Context=0x30000,Joe=0x40000,JoeSpec=0x41000,
    Attributes=0x42000,Copy=0x50000,CopySpec=0x51000,Local=0x60000,Action=0x70000,Event=0x71000,World=0x80000,Director=0x81000;
constexpr uint32_t CopyPair[2]={0xB222F72Fu,0xA1A0000Au},LocalPair[2]={0xB222F72Fu,0x84F4DFF8u},MeleeHit=0x5EED0001u;
std::map<uintptr_t,uint8_t> memory;
uint8_t Byte(uintptr_t at){const auto it=memory.find(at);return it==memory.end()?0:it->second;}
uint32_t Word(uintptr_t at){uint32_t v=0;for(unsigned i=0;i<4;++i)v|=uint32_t(Byte(at+i))<<(8*i);return v;}
void Put8(uintptr_t at,uint8_t v){memory[at]=v;}
void Put32(uintptr_t at,uint32_t v){for(unsigned i=0;i<4;++i)memory[at+i]=uint8_t(v>>(8*i));}
void Hp(uintptr_t body,uint32_t hp,uint32_t maximum=1000){Put32(body+0x33C,(maximum<<16)|hp);}
struct Entry{uint32_t kind,victims;uint8_t variant;uint32_t weight;};
// Joe 3 at CHSV01: grapple 0/1, trap 2, hit 3-5, player kill 6/7, human kill 8/9.
const Entry Descriptors[10]={{1,0xF,0,50},{1,0xF,1,50},{4,0xF,0,50},{0,0xF,0,50},{0,0xF,1,50},{0,0xF,2,50},
                             {2,0x1,0,50},{2,0x1,1,99},{2,0x2,2,50},{2,0x2,3,50}};
void Setup(uint32_t mode=3,uint32_t copyHp=500){
    memory.clear();
    Put32(Selector,uint32_t(Base+ck::SelectorVt));Put32(Selector+4,uint32_t(Context));Put32(Context+0x128,uint32_t(Joe));
    Put32(Selector+0x810,CopyPair[0]);Put32(Selector+0x814,CopyPair[1]);Put32(Selector+0x81C,mode);
    Put8(Selector+0x800,10);Put32(Selector+0x818,uint32_t(Table));Put32(Selector+0x820,0xFFFFFFFFu);
    for(unsigned i=0;i<10;++i){const uintptr_t d=Table+i*0x74;const auto& e=Descriptors[i];
        Put32(d+8,e.kind);Put32(d+0xC,e.victims);Put8(d+0x10,e.variant);Put8(d+0x12,0x0F);Put8(d+0x13,0xCD);Put32(d+0x14,e.weight);
        Put8(Selector+0x64+i*0x50,0xCB);}   // dump byte C8 | candidate | eligible
    Put32(Joe,uint32_t(Base+ck::CharacterVt));Put32(Joe+0x50,3);Put32(Joe+0x64,uint32_t(JoeSpec));Put32(Joe+0x34B4,uint32_t(Selector));
    Put32(Joe+0x1154,uint32_t(Attributes));Put32(JoeSpec+4,2);Put8(JoeSpec+0x1C,0);Put8(JoeSpec+0x1F,1);
    Put32(Attributes+0x2B0,0xBEEF0050u);  // short 80; +2B2 is another attribute
    Put32(Copy,uint32_t(Base+ck::CharacterVt));Put32(Copy+0x50,10);Put32(Copy+0x54,CopyPair[0]);Put32(Copy+0x58,CopyPair[1]);
    Put32(Copy+0x64,uint32_t(CopySpec));Put32(CopySpec+4,0);Put8(CopySpec+0x1C,1);Put8(CopySpec+0x1F,0);Hp(Copy,copyHp);
    Put32(Local,uint32_t(Base+ck::CharacterVt));Put32(Local+0x54,LocalPair[0]);Put32(Local+0x58,LocalPair[1]);
    Put32(Base+ck::MeleeHitEvent,MeleeHit);Put32(Base+0x12F0C88,uint32_t(World));Put32(World+0x5C,uint32_t(Director));
    Put32(Action,uint32_t(Base+ck::HitVictimVt));Put32(Action+4,uint32_t(Copy));Put32(Action+0x68,uint32_t(Joe));Put32(Event+8,MeleeHit);
}
ck::Copy TheCopy(){ck::Copy c;c.body=Copy;c.pair[0]=CopyPair[0];c.pair[1]=CopyPair[1];return c;}
bool Reset(){return ck::KillModeResetDue(Base,Selector,TheCopy(),Byte,Word);}
unsigned Grapple(unsigned chosen,uint32_t directions=0xF){return ck::GrappleForKill(Base,Selector,chosen,directions,Byte,Word);}
bool Stamp(bool copyLocal=false,uintptr_t copy=Copy){return ck::GrappleClockStampDue(Base,Action,Event,copy,copyLocal,Byte,Word);}
uint64_t Key(unsigned index){uintptr_t d=0;return aimp::npc_paired_descriptor::AndroidKey(Base,Selector,index,d,true,Byte,Word);}
}
int main(){
    // 1. Kill-mode revert: the emulated retail case (HP 500 > 80) is due for the copy.
    Setup();assert(Reset());
    Setup(3,81);assert(Reset());
    Setup(3,80);assert(!Reset());   // 310E76 jle: equal HP keeps kill mode, as for the local player
    Setup(3,50);assert(!Reset());   // genuinely low: retail keeps kill mode
    Setup(3,0);assert(!Reset());
    Setup(2);assert(!Reset());Setup(1);assert(!Reset());Setup(0);assert(!Reset());
    Setup();Put32(Attributes+0x2B0,0x0000FFFFu);assert(Reset());          // signed threshold -1
    Setup(3,500);Put32(Attributes+0x2B0,0x000001F4u);assert(!Reset());     // threshold 500 = HP
    Setup();Put32(Selector+0x810,LocalPair[0]);Put32(Selector+0x814,LocalPair[1]);assert(!Reset()); // the host's own player: retail's branch
    Setup();Put32(Selector+0x814,0);assert(!Reset());
    Setup();Put8(CopySpec+0x1F,1);assert(!Reset());   // inside the copy's ownership window retail reverts it itself
    Setup();Put8(CopySpec+0x1C,0);assert(!Reset());
    Setup();Put32(Copy,0);assert(!Reset());
    Setup();Put32(Copy+0x58,0x1234);assert(!Reset()); // a replaced body at the same address
    Setup();Put8(JoeSpec+0x1F,0);assert(!Reset());    // a client's passive replica: never ours
    Setup();Put32(JoeSpec+4,7);assert(Reset());       // heavy Joe: 2F3FB0 serves kinds 2 and 7
    Setup();Put32(JoeSpec+4,1);assert(!Reset());Setup();Put32(JoeSpec+4,0);assert(!Reset());
    Setup();Put32(Selector,uint32_t(Base+0xECC330));assert(!Reset());   // the Alien's selector class
    Setup();Put32(Joe+0x34B4,0x12345);assert(!Reset());
    Setup();Put32(Joe,0);assert(!Reset());
    Setup();Put32(Joe+0x1154,0);assert(!Reset());
    {Setup();ck::Copy none;assert(!ck::KillModeResetDue(Base,Selector,none,Byte,Word));}
    // 2. Kill -> grapple at the attack begin.
    Setup();
    assert(Key(6)&&Key(7)&&Key(6)!=Key(0)&&Key(0)&&Key(1));       // the kills have keys of their own (sent for the host's player only, npc_paired_native.cpp CaptureRow)
    assert(Grapple(6)==0&&Grapple(7)==1);            // same variant
    for(unsigned i:{0u,1u,2u,3u,4u,5u,8u,9u,10u,25u})assert(Grapple(i)==ck::NoGrapple); // no player kill chosen
    Setup();Put8(Selector+0x64+1*0x50,0xC9);assert(Grapple(7)==0&&Key(0)&&!Key(1));   // variant 1 not eligible: first eligible
    Setup();Put8(Selector+0x64,0xC9);Put8(Selector+0x64+0x50,0xC9);assert(Grapple(6)==ck::NoGrapple&&Grapple(7)==ck::NoGrapple);
    Setup();Put32(Table+0x14,0);assert(Grapple(6)==1);
    Setup();Put32(Table+0xC,0xE);assert(Grapple(6)==1);  // no player victims
    Setup();Put8(Table+0x74+0x12,0x2);assert(Grapple(7,0xF)==1&&Grapple(7,0x1)==0);
    Setup();Put32(Selector+0x820,7);assert(Grapple(7)==ck::NoGrapple);   // script-forced selection stands
    Setup();Put8(Selector+0x800,0);assert(Grapple(6)==ck::NoGrapple);
    Setup();Put8(Selector+0x800,26);assert(Grapple(6)==ck::NoGrapple);
    Setup();Put32(Selector,0);assert(Grapple(6)==ck::NoGrapple);
    assert(ck::GrappleForKill(Base,0,6,0xF,Byte,Word)==ck::NoGrapple);
    Setup();Put32(Table+6*0x74+0xC,0x3);assert(Grapple(6)==0);  // player and human victims: still a player kill
    // 3. Grapple clock stamp for a melee hit on the copy.
    Setup();assert(Stamp());
    assert(!Stamp(true));                                // inside its window retail stamped it
    assert(!Stamp(false,Local));
    Setup();Put32(Event+8,MeleeHit+1);assert(!Stamp());  // player_can_act and other events
    Setup();Put32(Base+ck::MeleeHitEvent,0);Put32(Event+8,0);assert(!Stamp());
    Setup();Put32(Action,uint32_t(Base+0xEAE278));assert(!Stamp());
    Setup();Put32(Action+4,uint32_t(Local));assert(!Stamp());
    Setup();Put32(Action+0x68,0);assert(!Stamp());
    Setup();Put8(JoeSpec+0x1F,0);assert(!Stamp());       // a replica's hit is the host's to stamp
    Setup();Put32(Joe,0);assert(!Stamp());
    Setup();Put32(World+0x5C,0);assert(!Stamp());
    assert(!ck::GrappleClockStampDue(Base,0,Event,Copy,false,Byte,Word)&&!ck::GrappleClockStampDue(Base,Action,0,Copy,false,Byte,Word));
    std::puts("npc_copy_kill: copy kill-mode revert (HP>threshold), kill 6/7 -> keyed grapple 0/1, copy melee-hit clock stamp PASS");
}
