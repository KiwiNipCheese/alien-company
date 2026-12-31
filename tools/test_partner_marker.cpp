// [render] partner_marker decision (render/partner_marker.h): when the locator
// above the bound partner is drawn, how opaque and how large.
#include "render/partner_marker.h"
#include <cassert>
#include <cmath>
#include <crtdbg.h>
#include <cstdio>
#include <cstdlib>
#include <initializer_list>
#include <limits>

namespace {
using namespace aimp::partner_marker;

void OffUnlessEnabledAndBound(){
    Settings off;assert(!Decide(off,true,true,30).draw&&Decide(off,true,true,30).skip==Skip::Disabled);
    Settings on;on.enabled=true;
    assert(Decide(on,false,true,30).skip==Skip::NoPartner);
    assert(Decide(on,true,false,30).skip==Skip::NoCamera);
    assert(Decide(on,true,true,std::numeric_limits<float>::quiet_NaN()).skip==Skip::Invalid);
    assert(Decide(on,true,true,-1).skip==Skip::Invalid);
    assert(Decide(on,true,true,30).draw&&Decide(on,true,true,30).skip==Skip::None);
}

void NothingNearbyThenAFadeIn(){
    Settings s;s.enabled=true;s.minM=8;s.alpha=0.35f;
    for(float d:{0.0f,2.0f,7.99f,8.0f})assert(!Decide(s,true,true,d).draw&&Decide(s,true,true,d).skip==Skip::Near);
    const auto a=Decide(s,true,true,8.5f),b=Decide(s,true,true,9.5f),c=Decide(s,true,true,11.0f);
    assert(a.draw&&b.draw&&c.draw&&a.alpha<b.alpha&&b.alpha<c.alpha);
    assert(c.alpha<=s.alpha+1e-6f);
}

void DimmerAndLargerWithDistance(){
    Settings s;s.enabled=true;s.minM=8;s.alpha=0.35f;
    const auto mid=Decide(s,true,true,15),far=Decide(s,true,true,40),beyond=Decide(s,true,true,200);
    assert(mid.draw&&far.draw&&beyond.draw);
    assert(far.alpha<mid.alpha&&std::fabs(far.alpha-s.alpha*FarAlphaShare)<1e-4f&&std::fabs(beyond.alpha-far.alpha)<1e-4f);
    assert(mid.halfM<far.halfM&&far.halfM<=MaxHalfM&&beyond.halfM==MaxHalfM);
    // Never more opaque than configured, never invisible-but-drawn.
    for(float d=8.01f;d<300;d+=0.37f){const auto x=Decide(s,true,true,d);if(x.draw)assert(x.alpha>0.004f&&x.alpha<=s.alpha+1e-6f&&x.halfM>=MinHalfM);}
}

void ZeroMinimumDrawsAtOnce(){
    // The twin scenario's setting: the twins stand a metre or two apart.
    Settings s;s.enabled=true;s.minM=0;s.alpha=0.35f;
    const auto d=Decide(s,true,true,1.2f);
    assert(d.draw&&std::fabs(d.alpha-0.35f)<0.01f&&d.halfM==MinHalfM);
    assert(Decide(s,true,true,0).draw);
}
}

int main(){
    _CrtSetReportMode(_CRT_ASSERT,_CRTDBG_MODE_FILE);_CrtSetReportFile(_CRT_ASSERT,_CRTDBG_FILE_STDERR);
    _set_abort_behavior(0,_WRITE_ABORT_MSG|_CALL_REPORTFAULT);
    OffUnlessEnabledAndBound();NothingNearbyThenAFadeIn();DimmerAndLargerWithDistance();ZeroMinimumDrawsAtOnce();
    std::puts("partner_marker: off unless enabled and bound, nothing within the minimum, fade in, dimmer and larger with distance PASS");
}
