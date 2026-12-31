// What the partner's copy has in its hand (src/game/copy_hand.h).
#include "game/copy_hand.h"
#include <cassert>
#include <cstdio>
#include <cstring>
using namespace aimp::copy_hand;
int main(){
    // The jack's clock stands still only while its owner has the jack out and the copy too.
    assert(HoldsClock(true,2,2)&&!HoldsClock(false,2,2)&&!HoldsClock(true,10,2)&&!HoldsClock(true,2,1)&&!HoldsClock(true,0xFF,2));
    // Not drawn is an empty hand, whichever slot is selected.
    assert(Seen(1,0)==Seen(10,0)&&Seen(2,1)==2&&Seen(10,1)==kEmptySlot&&Seen(9,1)==9);
    {   // What the look did is no change of the copy's own; the next one is, with its age.
        Trace t;assert(!t.Changed(10,0,100));t.Left(2,1,120);assert(!t.Changed(2,1,130)&&t.changes==0);
        assert(t.Changed(10,0,520)&&t.changes==1&&t.last.fromSlot==2&&t.last.slot==10&&t.last.sinceLookMs==400);
        assert(!std::strcmp(Why(t.last),"its own game put the jack away"));t.Left(10,0,520);assert(!t.Changed(10,0,900)&&t.changes==1);
        t.Left(2,1,1000);assert(t.Changed(10,0,1400)&&t.last.sinceLookMs==400);}
    {Change c;assert(!std::strcmp(Why(c),"no change of its own seen"));c.at=1;c.fromSlot=1;c.slot=2;assert(!std::strcmp(Why(c),"it struck"));
     c.fromSlot=6;c.slot=1;assert(!std::strcmp(Why(c),"it let go of the tracker's button"));c.fromSlot=9;assert(!std::strcmp(Why(c),"its item is gone"));
     assert(std::strcmp(Why(c,true),Why(c))&&!std::strncmp(Why(c,true),"the right slot",14));}
    {   // Half a second counts once per time it is wrong.
        Apart a;assert(!a.Step(true,1000)&&a.Step(true,1500)==500&&!a.times&&a.Step(true,1501)==501&&a.times==1&&a.Step(true,3000)==2000&&a.times==1);
        assert(!a.Step(false,3100)&&a.longestMs==2000&&!a.Step(true,3200)&&a.Step(true,3800)==600&&a.times==2&&a.longestMs==2000);}
    // The device's tool goes at once when its owner draws something after the animation, not for what it held before.
    assert(ToolGoes(true,100,101)&&!ToolGoes(true,100,100)&&!ToolGoes(true,100,90)&&!ToolGoes(true,0,200)&&!ToolGoes(true,100,0)&&!ToolGoes(false,100,200));
    std::puts("copy_hand: the jack's clock, what is seen, own changes and their reason, time apart, the device's tool PASS");
}
