#include "game/running_screens_policy.h"
#include "game/screen_gate.h"
#include <cassert>
#include <cstdio>
#include <initializer_list>
using namespace aimp::running_screens;
static Closer::Do Run(Closer& c,const Player& p,const World& w,uint32_t from,uint32_t to){
    auto last=Closer::Do::Nothing;for(uint32_t t=from;t<=to;t+=16)if(const auto d=c.Step(true,p,w,t);d!=Closer::Do::Nothing)last=d;return last;}
int main(){
    {DownScreens d;unsigned n=0,first=0;for(unsigned t=1000;t<4000;t+=16)if(d.Due(true,t)){++n;if(!first)first=t;}    // once the device's own way out has had its time, then once a second
     assert(n==3&&first>=1000+DownScreens::kAfterMs&&first<1000+DownScreens::kAfterMs+17&&!d.Due(false,4000)&&!d.Due(true,4016));}
    Player fine;fine.known=true;fine.health=1000;fine.mode=1;const World calm;
    {Closer c;assert(Run(c,fine,calm,1000,600000)==Closer::Do::Nothing);}
    // Each thing that takes the player: the hub's own way out first, taken off the screen when that does not come.
    struct Case {Player p;Why why;bool force;} cases[]={{fine,Why::Grabbed,false},{fine,Why::Hurt,false},{fine,Why::Down,true},{fine,Why::Scene,false},{fine,Why::Falls,false},{fine,Why::Down,true},{fine,Why::Load,true}};
    cases[0].p.paired=true;cases[1].p.health=999;cases[2].p.down=true;cases[3].p.mode=5;cases[4].p.mode=9;cases[5].p.health=0;cases[6].p.known=false;
    for(const auto& k:cases){Closer c;assert(c.Step(true,fine,calm,1000)==Closer::Do::Nothing);
        assert(c.Step(true,k.p,calm,1016)==(k.force?Closer::Do::Force:Closer::Do::Ask)&&c.why==k.why);
        if(!k.force){assert(c.Step(true,k.p,calm,1032)==Closer::Do::Nothing);          // not every frame
            assert(c.Step(true,k.p,calm,1016+Closer::kAgainMs)==Closer::Do::Ask);
            assert(c.Step(true,fine,calm,1016+Closer::kForceMs)==Closer::Do::Force);}  // the reason may be over: it goes all the same
        assert(c.Step(false,fine,calm,5000)==Closer::Do::Nothing&&c.why==Why::None);}
    for(auto w:{World{true,false,true},World{false,true,true}}){Closer c;c.Step(true,fine,calm,1000);assert(c.Step(true,fine,w,1016)==Closer::Do::Force);}
    {Closer c;c.Step(true,fine,calm,1000);Player p=fine;p.health=500;assert(c.Step(true,p,calm,1016)==Closer::Do::Ask&&c.why==Why::Hurt);   // hurt, then down
     p.down=true;assert(c.Step(true,p,calm,1032)==Closer::Do::Force&&c.why==Why::Down);}
    {Closer c;c.Step(true,fine,calm,1000);World w;w.partner=false;assert(c.Step(true,fine,w,1016)==Closer::Do::Ask&&c.why==Why::Alone);}
    // Opened in a cupboard, badly hurt, while down: no reason to close. A medkit still at work, then a hit.
    {Player p=fine;p.mode=5;p.health=100;p.down=true;Closer c;assert(Run(c,p,calm,1000,9000)==Closer::Do::Nothing);
     p.health=400;assert(c.Step(true,p,calm,9016)==Closer::Do::Nothing);p.health=399;assert(c.Step(true,p,calm,9032)==Closer::Do::Ask&&c.why==Why::Hurt);}
    // Closed by hand, at every frame time: a press is kept until the map goes. `ready`: when the map can take its way out; `own`: when the game itself takes the key.
    using Do=Leaving::Do;
    for(uint32_t frame:{3u,7u,8u,16u,33u,100u,290u})for(uint32_t press:{16u,150u,400u,900u,3000u})for(int key=0;key<2;++key)for(int mode=0;mode<4;++mode){
        const uint32_t ready=mode==1?1200:0;const bool own=mode==2,never=mode==3;             // 0: the game misses it; 1: ... and the map is not ready yet; 2: the game does it; 3: nothing works
        Leaving l;uint32_t exits=0,goingAt=0,forcedAt=0,first=0;
        for(uint32_t t=0;t<6000&&!forcedAt;t+=frame){
            if(goingAt&&t-goingAt>=400)break;                                                // its closing animation is over: gone
            Leaving::Now is;is.there=true;is.going=goingAt!=0;const bool down=t>=press&&t<press+(frame>90?frame:90);
            is.escape=key==0&&down;is.map=(key==1&&down)||t<80;                              // Tab opened it and is still held then
            if(down&&!first)first=t?t:1;
            const auto d=l.Step(is,t+1000);
            if(t<press)assert(d==Do::Nothing);
            if(own&&first&&!goingAt&&t>=first)goingAt=t?t:1;
            if(d==Do::Exit){++exits;if(!never&&!goingAt&&t>=ready)goingAt=t;}
            if(d==Do::Force)forcedAt=t;
            assert(d!=Do::Back);}
        if(key==1&&(press==16||(press==150&&frame>90)))continue;                              // Tab was not seen let go: no second press
        if(never)assert(forcedAt&&forcedAt-first<=Leaving::kForceMs+frame);
        else{assert(goingAt&&!forcedAt);if(own)assert(!exits);else assert(goingAt-first<=(ready>first?ready-first:0)+Leaving::kOwnMs+Leaving::kAgainMs+2*frame);}}
    for(int held=0;held<2;++held){Leaving l;Leaving::Now is;is.escape=held;l.Step(is,1000);is.there=is.map=is.escape=true;l.Step(is,1290);      // Escape in the very frame that brings the map ...
     is.escape=is.map=false;assert(l.Step(is,1500)==(held?Do::Nothing:Do::Exit));}                                                            // ... or still held from before: none
    {Leaving l;Leaving::Now is;is.there=is.handOn=true;l.Step(is,1000);is.escape=true;assert(l.Step(is,1016)==Do::Back);     // over a container: handed on at once, then as any other
     assert(l.Step(is,1032)==Do::Nothing&&l.Step(is,1016+Leaving::kOwnMs)==Do::Exit&&l.Step(is,1016+Leaving::kOwnMs+16)==Do::Nothing);
     is.there=false;assert(l.Step(is,3000)==Do::Nothing);is.there=true;is.escape=false;l.Step(is,3016);assert(l.Step(is,9000)==Do::Nothing);}   // gone and opened again: nothing left over
    // The input gate ends by itself.
    aimp::screen_gate::Hold(0x1234);assert(aimp::screen_gate::InputHeld(0x1234)&&!aimp::screen_gate::InputHeld(0x1235)&&!aimp::screen_gate::InputHeld(0));
    aimp::screen_gate::at=uint32_t(GetTickCount64())-aimp::screen_gate::kMs-1;assert(!aimp::screen_gate::InputHeld(0x1234));
    aimp::screen_gate::Hold(0x1234);aimp::screen_gate::Free();assert(!aimp::screen_gate::InputHeld(0x1234));
    std::puts("running screens: every reason closes the map, the input gate ends by itself PASS");
}
