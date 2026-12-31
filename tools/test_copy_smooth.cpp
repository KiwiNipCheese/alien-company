// game/copy_smooth_policy.h: how a correction of the partner's body is drawn.
#include "game/copy_smooth_policy.h"
#include <cassert>
#include <cstdio>
using namespace aimp;
namespace cs=copy_smooth;namespace fr=full_player_remote;
namespace {
bool Near(float a,float b,float e=1e-3f){return std::fabs(a-b)<e;}
const auto open_=[](const float*,const float*){return true;};
const auto wall=[](const float*,const float*){return false;};
// Solid inside the corner of Corner(): x over .3 and z under 1.7.
const auto inside=[](const float* a,const float* b){for(int i=0;i<=50;++i){const float t=i/50.f,x=a[0]+(b[0]-a[0])*t,z=a[2]+(b[2]-a[2])*t;if(x>.3f&&z<1.7f)return false;}return true;};
// A door across the way at z=1.2, shut again behind the owner.
const auto door=[](const float* a,const float* b){return (a[2]<1.2f)==(b[2]<1.2f);};
fr::Trail Corner(){                                   // 2 m along z, then 2 m along x
    fr::Trail t;for(unsigned i=0;i<=20;++i){const float p[3]={0,0,i*.1f};t.Add(1,p,false);}
    for(unsigned i=1;i<=20;++i){const float p[3]={i*.1f,0,2};t.Add(1,p,false);}return t;
}
void Verdicts(){
    const fr::Trail none;cs::Path p;const float a[3]={0,0,0},near_[3]={.8f,0,0},far_[3]={6,0,0},up[3]={.5f,2.f,0},tiny[3]={.01f,0,0},step[3]={.6f,.4f,0};
    assert(cs::Plan(a,near_,none,false,false,open_,p)==cs::Verdict::Eased&&p.count==2&&Near(p.length,.8f));
    assert(cs::Plan(a,near_,none,true,false,open_,p)==cs::Verdict::First);
    assert(cs::Plan(a,far_,none,false,false,open_,p)==cs::Verdict::Far);          // a lift, an arrival: drawn there at once
    assert(cs::Plan(a,up,none,false,false,open_,p)==cs::Verdict::Height);
    assert(cs::Plan(a,near_,none,false,false,wall,p)==cs::Verdict::Blocked&&!p.count);
    assert(cs::Plan(a,tiny,none,false,false,open_,p)==cs::Verdict::Small);
    assert(cs::Plan(a,near_,none,false,true,open_,p)==cs::Verdict::Eased);        // the last step after a ladder
    const float two[3]={2,0,0};assert(cs::Plan(a,two,none,false,true,open_,p)==cs::Verdict::Far);
    assert(cs::Plan(a,step,none,false,true,open_,p)==cs::Verdict::Height);
}
void Aiming(){
    uint8_t a[41];for(auto& v:a)v=fr::kReleased;assert(!cs::Aims(a));
    a[fr::kSprintSlot]=fr::kHeldBit;assert(!cs::Aims(a));
    for(const unsigned i:{10u,37u,11u,14u}){a[i]=fr::kHeldBit;assert(cs::Aims(a));a[i]=fr::kPressBit;assert(cs::Aims(a));a[i]=fr::kReleased;}
}
void AroundTheCorner(){
    const auto way=Corner();cs::Path p;const float from[3]={0,0,.5f},to[3]={2,0,2};
    assert(!inside(from,to)&&cs::Plan(from,to,way,false,false,door,p)==cs::Verdict::Blocked&&!p.count);
    assert(cs::Plan(from,to,way,false,false,inside,p)==cs::Verdict::Eased);
    assert(Near(p.length,3.5f,.02f));
    float at[3];p.Before(2.f,at);assert(Near(at[0],0,.06f)&&Near(at[2],2,.06f));   // past the corner, not through it
    p.Before(0,at);assert(Near(at[0],2)&&Near(at[2],2));p.Before(99,at);assert(Near(at[2],.5f));
    const float off[3]={-1,0,.5f};assert(cs::Plan(off,to,way,false,false,wall,p)!=cs::Verdict::Eased);      // beside it, behind a wall
    assert(cs::Plan(off,to,way,false,false,open_,p)==cs::Verdict::Eased);
}
void Glide(){
    for(const float speed:{0.f,1.5f,5.f,50.f})for(const float metres:{.1f,.8f,1.5f,3.9f}){
        cs::Path p;const float a[3]={0,0,0},b[3]={metres,0,0};p.Add(a);p.Add(b);cs::Ease e;e.Begin(p,speed,1000);
        assert(e.on&&e.ms>=cs::kShortestMs&&e.ms<=cs::kLongestMs);
        float o[3],last=-metres,most=0;assert(e.Offset(1000,o)&&Near(o[0],-metres));
        for(double t=1000+1000/60.;t<1600;t+=1000/60.){const bool on=e.Offset(t,o);assert(o[0]>=last-1e-4f&&o[0]<=1e-4f);most=(std::max)(most,o[0]-last);last=o[0];if(!on)break;}
        assert(!e.on&&Near(last,0));
        assert(most<(std::max)(metres*.16f+.02f,.03f)*1.6f);                       // no frame takes more than a quarter of it
    }
    // A sprinting body put right by the common 0.5-1 m: it stands 140 ms, then takes 150 ms to its pace; the picture never stops or rushes.
    for(const float metres:{.5f,.75f,1.f}){
        cs::Path p;const float a[3]={0,0,0},b[3]={metres,0,0};p.Add(a);p.Add(b);cs::Ease e;e.Begin(p,5,0);
        const auto body=[](double ms){const float t=float((std::max)(ms-140,0.)/1000);return t<.15f?5*t*t/.3f:.375f+5*(t-.15f);};
        float o[3],last=-metres;for(double t=1000/60.;t<700;t+=1000/60.){e.Offset(t,o);const float at=body(t)+o[0],v=(at-last)*60;last=at;assert(v>1.3f&&v<6.5f);}
    }
    cs::Ease none;float o[3];assert(!none.Offset(5,o)&&o[0]==0);
    cs::Path one;const float a[3]={1,1,1};one.Add(a);one.Add(a);none.Begin(one,3,0);assert(!none.on);
}
}
int main(){Verdicts();Aiming();AroundTheCorner();Glide();std::puts("copy smooth: ok");}
