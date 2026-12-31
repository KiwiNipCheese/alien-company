// Who may strike a Joe that holds somebody (src/game/holder_swing.h).
#include "game/holder_swing.h"
#include <cassert>
#include <cstdio>
#include <map>
namespace {
constexpr uint32_t Base=0x400000,Own=0x60000,Copy=0x50000,Joe=0x40000,Other=0x41000,Act=0x70000,Idle=0x71000;
std::map<uint32_t,uint32_t> memory{{Joe+0x36C,Act},{Act,Base+aimp::holder_swing::kGrab},{Act+4,Joe},{Act+0x44,Own},{Other+0x36C,Idle},{Idle,Base+0xEAD858},{Idle+4,Other},{Idle+0x44,Own}};
uint32_t Word(uint32_t at){const auto it=memory.find(at);return it==memory.end()?0:it->second;}
}
int main(){
    using namespace aimp::holder_swing;
    assert(Holds(Base,Joe,Word)==Own&&!Holds(Base,Other,Word)&&!Holds(Base,0,Word));   // +44 of another action means something else
    memory[Act+4]=Other;assert(!Holds(Base,Joe,Word));memory[Act+4]=Joe;               // an action that is not this Joe's
    assert(HoldsPartner(Own,Copy,Own,Copy)&&HoldsPartner(Copy,Own,Own,Copy));
    assert(!HoldsPartner(Own,Own,Own,Copy)&&!HoldsPartner(Copy,Copy,Own,Copy));        // the one who is held: the game's own rule stands
    assert(!HoldsPartner(0x1234,Own,Own,Copy)&&!HoldsPartner(Own,0x1234,Own,Copy));    // a third character on either side
    assert(!HoldsPartner(Own,Copy,Own,0)&&!HoldsPartner(0,Own,Own,Copy)&&!HoldsPartner(Own,Copy,0,Copy));
    constexpr uint32_t Box=0x90000;std::map<uintptr_t,uint32_t> box{{Box+4,Joe},{Box+4+0x2C,Copy},{Box+4+17*0x2C,Copy},{Box+4+18*0x2C,Copy}};
    const auto word=[&](uintptr_t at){const auto it=box.find(at);return it==box.end()?0u:it->second;};const auto put=[&](uintptr_t at,uint32_t v){box[at]=v;};
    bool hidden[kPlaces]{};const auto before=box;
    assert(Hide(Box,Copy,hidden,word,put)==2&&word(Box+4)==Joe&&!word(Box+4+0x2C)&&!word(Box+4+17*0x2C)&&word(Box+4+18*0x2C)==Copy);   // the last place, and not one more
    Show(Box,Copy,hidden,word,put);assert(box==before);
    assert(!Hide(Box,0,hidden,word,put)&&!Hide(Box,Own,hidden,word,put)&&box==before);
    for(const uint16_t ammo:{0,1,25,4,5,9,27})assert(Gun(ammo));                       // revolver, shotgun, bolt gun
    for(const uint16_t ammo:{6,22,29,2,3,10,0xFFFF})assert(!Gun(ammo));                // flamethrower, a blow, the baton, anything else, nothing read
    assert(AfterShot(6400,5625,true)==Shot::Stagger);
    assert(AfterShot(6400,6400,true)==Shot::No&&AfterShot(0,0,true)==Shot::No);        // no harm done: no way out
    assert(AfterShot(6400,5625,false)==Shot::No);                                      // the shot's own receiver has ended the hold already
    assert(AfterShot(100,0,true)==Shot::Dead&&AfterShot(100,0,false)==Shot::Dead);     // a dead Joe does not stagger
    std::puts("holder swing: ok");
    return 0;
}