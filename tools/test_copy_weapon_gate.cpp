// Whose hands a swing or a grab works on (src/game/copy_weapon_gate.h).
#include "game/copy_weapon_gate.h"
#include <cassert>
#include <cstdio>
#include <map>
namespace {
constexpr uint32_t Copy=0x50000,Local=0x60000,Joe=0x40000,CopyAct=0x70000,LocalAct=0x71000,CopyInput=0x80000,LocalInput=0x81000;
std::map<uintptr_t,uint32_t> memory{{CopyAct+4,Copy},{LocalAct+4,Local},{CopyInput+0x24,Copy},{LocalInput+0x24,Local},{Joe+4,0x1234}};
uint32_t Word(uintptr_t at){const auto it=memory.find(at);return it==memory.end()?0:it->second;}
}
int main(){
    using namespace aimp::copy_weapon;
    constexpr uint32_t Hit=0x2686C4,Grab=0x27569E;
    assert(AskedByCopy(Copy,Hit,CopyAct,0,Word)&&AskedByCopy(Copy,Grab,CopyAct,0x1111,Word));
    assert(AskedByCopy(Copy,0x26F8F8,Copy,0,Word));                       // the body itself in ESI
    assert(!AskedByCopy(Copy,Hit,LocalAct,CopyInput,Word));               // this machine's own hit: EDI means nothing there
    assert(AskedByCopy(Copy,SwingReturn,0,CopyInput,Word)&&AskedByCopy(Copy,SwingReturn,Joe,CopyInput,Word));
    assert(!AskedByCopy(Copy,SwingReturn,Joe,LocalInput,Word));
    assert(!AskedByCopy(Copy,SwingReturn,Copy,LocalInput,Word));          // this player strikes at the partner: its own jack
    assert(!AskedByCopy(0,Hit,CopyAct,CopyInput,Word)&&!AskedByCopy(0,SwingReturn,0,0,Word)&&!AskedByCopy(Copy,SwingReturn,0,0,Word)&&!AskedByCopy(Copy,Hit,0,0,Word));
    assert(Remembers(-1,1)&&Remembers(-1,0)&&!Remembers(1,5)&&!Remembers(-1,2)&&!Remembers(-1,9)&&!Remembers(-1,10)&&!Remembers(-1,6));
    std::puts("copy weapon gate: ok");
    return 0;
}
