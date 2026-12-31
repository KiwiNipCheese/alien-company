// A joined player's black picture (src/render/dark_frame_policy.h): said once after three seconds, never for a picture that is dark on purpose.
#include "render/dark_frame_policy.h"
#include <cassert>
#include <cstdio>
using namespace aimp::dark_frame;
int main(){
    Watch w;assert(!w.Wants(5)&&!w.on);w.Begin(1000);assert(w.Wants(1000));
    uint32_t t=1000;unsigned said=0;for(;t<20000;t+=kEveryMs){assert(w.Wants(t));if(w.Sample(1,false,t)){++said;assert(t-1000>=kDarkMs&&t-1000<kDarkMs+kEveryMs);}assert(!w.Wants(t+1));}
    assert(said==1);assert(!w.Wants(1000+kWatchMs+1)&&!w.on);
    w.Begin(0);for(t=0;t<kWatchMs;t+=kEveryMs)assert(!w.Sample(0,true,t));                         // the cover, a film, the menu
    w.Begin(50000);for(t=50000;t<70000;t+=kEveryMs)assert(!w.Sample((t/kEveryMs)%8?0:40,false,t)); // a lamp that blinks every two seconds
    w.Begin(100);assert(!w.Sample(kMayShine,false,100)&&w.Sample(0,false,100+kDarkMs));
    assert(Brightest(0xFF030201u,1)==3&&Brightest(0xFF010203u,2)==3&&Brightest(0xC0000000u|1023u<<10,3)==255&&Brightest(0xFF000000u,1)==0&&Brightest(0xC0000000u,3)==0);
    std::puts("dark frame: watch and pixels PASS");return 0;
}
