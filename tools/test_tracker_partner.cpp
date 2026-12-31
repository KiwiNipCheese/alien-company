// The partner on the motion tracker (src/game/tracker_partner.h): the same place the game's own 431E40 gives a contact. The rows are answers of the
// retail code (tools/snapshot/tracker_partner_check.py), run on a memory dump.
#include "game/tracker_partner.h"
#include <cassert>
#include <cstdio>
using namespace aimp::tracker_partner;
namespace {
View Screen(float yaw){View v;v.at[0]=10;v.at[1]=2;v.at[2]=-5;v.ahead[0]=std::sin(yaw);v.ahead[2]=std::cos(yaw);v.range=23;v.fadeFrom=15;v.more=-1;v.fades=true;return v;}
bool Near(float a,float b){return std::fabs(a-b)<1e-4f;}
}
int main(){
    Spot s;const float ahead[3]={10,2,0},right[3]={15,2,-5},high[3]={10,11.5f,0},far_[3]={10,2,17.5f},edge[3]={10,2,14};
    assert(Place(Screen(0),ahead,0,s)&&Near(s.x,0)&&Near(s.y,-5.f/23)&&Near(s.strength,1)&&Near(s.metres,5));       // ahead is up
    assert(Place(Screen(0),right,0,s)&&Near(s.x,5.f/23)&&Near(s.y,0));                                              // to the right is right
    assert(Place(Screen(1.5707963f),right,0,s)&&Near(s.x,0)&&Near(s.y,-5.f/23));                                    // turned to it
    assert(!Place(Screen(0),high,0,s)&&!Place(Screen(0),far_,0,s));                                                 // another floor; beyond 22 m
    assert(Place(Screen(0),edge,0,s)&&Near(s.strength,0.5f));                                                       // fades from 15 m to 23 m
    assert(Place(Screen(0),ahead,0.15f,s)&&Near(s.strength,0.85f));                                                 // hardly moves
    auto v=Screen(1);v.turned=true;assert(Place(v,right,0,s)&&Near(s.x,5.f/23)&&Near(s.y,0));
    v=Screen(0);v.range=0;assert(!Place(v,ahead,0,s));v=Screen(0);v.ahead[0]=NAN;assert(!Place(v,ahead,0,s));
    Mode m{};Look l{};for(uint32_t i=0;i<4;++i)assert(ParseMode(kModes[i],m)&&m==Mode(i));for(uint32_t i=0;i<2;++i)assert(ParseLook(kLooks[i],l)&&l==Look(i));
    assert(!ParseMode("",m)&&!ParseMode("beep",m)&&!ParseLook("red",l));
    const float steps[12]={0.01f,0,0,0,0.01f,0,0.02f,0,0.01f,0,0.02f,0},times[3]={0.02f,0.02f,0.01f},none[3]{};
    assert(Near(Speed(steps,times),1.f)&&Speed(steps,none)==0);
    assert(!Held(0,5)&&Held(1000,1000)&&Held(1001,1000)&&Held(1000,1700)&&!Held(1000,1701)&&Held(0xFFFFFFF0u,0x10)&&!Held(0xFFFFFFF0u,0x1000));
    uint32_t rgb=1;assert(ParseColor("ff8020",rgb)&&rgb==0xFF8020&&ParseColor("000000",rgb)&&rgb==0);
    assert(!ParseColor("",rgb)&&!ParseColor("FF802",rgb)&&!ParseColor("FF80200",rgb)&&!ParseColor("orange",rgb)&&!ParseColor("#FF802",rgb)&&rgb==0);
    std::puts("tracker partner: ok");
    return 0;
}
