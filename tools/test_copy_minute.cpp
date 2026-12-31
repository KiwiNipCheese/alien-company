#undef NDEBUG
#include "../src/game/copy_minute.h"
#include <cassert>
#include <cmath>
#include <cstdio>
using namespace aimp::copy_minute;
int main(){
    Spread s(10);assert(s.At(.5f)==0);
    for(int i=1;i<=100;++i)s.Add(float(i));
    assert(std::fabs(s.At(.5f)-60)<=10&&std::fabs(s.At(.95f)-100)<=10&&s.top==100&&s.At(.999f)<=100);
    s.Add(5000);assert(s.top==5000&&s.At(.5f)<=60);s.Add(-1);s.Add(NAN);assert(s.top==5000);s.Clear();assert(!s.n&&s.step==10&&s.top==0);
    Every e;assert(!e.Due(5)&&!e.Due(60004)&&e.Due(60005)&&!e.Due(60006)&&e.Due(120005));
    Arrivals a;a.Took(1000);a.Took(1025);a.Took(1145);a.Took(1500);assert(a.n==4&&a.longest==355&&a.over100==2&&a.over250==1);
    a.Refused("x");a.Clear();assert(!a.n&&!a.refused);a.Took(1520);assert(a.longest==20);
    assert(Slots(0)=="none"&&Slots(1ull<<8|1ull<<11)=="8 11");
    std::puts("copy_minute ok");return 0;
}
