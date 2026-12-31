// Whose action asks for the local camera (src/game/copy_camera_gate.h): the 26 callers of 33540 keep the action in ESI
// (+4 = its body) or, at 268ADC, 26FFDB and 2703F9, the body itself.
#include "game/copy_camera_gate.h"
#include "game/own_view.h"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <map>
namespace {
constexpr uint32_t Copy=0x50000,Local=0x60000,Joe=0x40000,CopySwing=0x70000,LocalSwing=0x71000,JoeGrab=0x72000;
std::map<uintptr_t,uint32_t> memory{{CopySwing+4,Copy},{LocalSwing+4,Local},{JoeGrab+4,Joe},{Local+4,Copy+0x10}};
uint32_t Word(uintptr_t at){const auto it=memory.find(at);return it==memory.end()?0:it->second;}
}
int main(){
    using aimp::copy_camera::AskedByCopy;
    assert(AskedByCopy(Copy,CopySwing,Word));      // the partner's swing, as 25C664 (release) passes it
    assert(AskedByCopy(Copy,Copy,Word));           // the same swing's setup: ESI already holds the body
    assert(!AskedByCopy(Copy,LocalSwing,Word));    // this machine's own player: retail
    assert(!AskedByCopy(Copy,Local,Word));
    assert(!AskedByCopy(Copy,JoeGrab,Word));       // an NPC's action against the copy
    assert(!AskedByCopy(0,CopySwing,Word)&&!AskedByCopy(0,0,Word)); // no copy: nothing is refused, unreadable memory included
    assert(!AskedByCopy(Copy,0,Word)&&!AskedByCopy(Copy,0x99999,Word));
    // Names of the private graphs' cameras: marked once, cut to what the engine keeps (31), the empty name untouched.
    using namespace aimp::copy_camera;
    char out[kNameBytes];
    assert(!std::strcmp(PrivateName(out,"cutscene_bone_camera"),"~cutscene_bone_camera"));
    const char* marked="~cutscene_bone_camera";assert(PrivateName(out,marked)==marked&&Marked(marked)&&!Marked("cutscene_bone_camera")&&!Marked("")&&!Marked(nullptr));
    assert(PrivateName(out,nullptr)==nullptr);const char* empty="";assert(PrivateName(out,empty)==empty);
    std::memset(out,'x',sizeof(out));const char* cut=PrivateName(out,"1234567890123456789012345678901234567890");
    assert(std::strlen(cut)==kNameBytes-1&&cut[0]=='~'&&cut[1]=='1');
    std::memset(out,'x',sizeof(out));PrivateName(out,"ab");for(unsigned i=3;i<kNameBytes;++i)assert(!out[i]);      // the setters copy all 32 bytes
    // The watch: only a view that stays on the partner's body, again if it does not hold.
    Watch w;assert(!w.Due(true,1000)&&!w.Due(true,1999)&&w.Due(true,2000)&&!w.Due(true,2500)&&w.Due(true,3000));
    assert(!w.Due(false,3100)&&!w.Due(true,3200)&&!w.Due(false,3900)&&!w.Due(true,4000)&&!w.Due(true,4999)&&w.Due(true,5000));
    Watch zero;assert(!zero.Due(true,0)&&!zero.Due(true,900)&&zero.Due(true,1001));
    // --- the own player's narrow view (own_view.h) ---
    namespace ov=aimp::own_view;constexpr uint32_t A=0xA40364A0u,B=0x2C941B28u;
    {ov::Cameras c;c.On(A,10);c.On(B,20);c.On(A,30);assert(c.count==2&&c.parents[1]==A&&c.at[1]==30);c.Off(A);assert(c.count==1&&c.parents[0]==B);c.Off(A);c.Off(B);assert(!c.count);
     for(uint32_t i=1;i<=12;++i)c.On(i,i);assert(c.count==ov::Cameras::kMost&&c.parents[0]==5&&c.parents[c.count-1]==12);c.On(0,1);assert(c.count==ov::Cameras::kMost);}
    // t: near the wrap of the tick. `step` runs a state for a time and returns the first answer that is not None, and when it came.
    const uint32_t t=0xFFFFF000u;
    auto run=[&](ov::Watch& w,const ov::Cameras& c,ov::State s,uint32_t from,uint32_t ms,float speed,uint32_t& at){
        for(uint32_t i=0;i<=ms;i+=20){s.x=speed*float(i)/1000.f;const auto r=w.See(c,s,from+i);if(r!=ov::Step::None){at=i;return r;}}return ov::Step::None;};
    uint32_t at=0;ov::State walks;walks.movement=walks.shown=true;ov::State climbs;climbs.shown=true;
    {   // The live case: the climb was cut, its interaction still holds, the player stands: lifted after a second.
        ov::Cameras c;c.On(A,t);ov::Watch w;auto s=climbs;s.interaction=ov::kVentInteraction;
        for(uint32_t i=0;i<1600;i+=20){w.Authored(t+i);assert(w.See(c,s,t+i)==ov::Step::None);}
        s.movement=true;assert(run(w,c,s,t+1600,3000,0,at)==ov::Step::Lift&&at==ov::kWaitMs&&w.parent==A);
        c.Off(A);assert(w.See(c,s,t+4000)==ov::Step::None&&!w.tries);}
    {   // Any other device: only once its user walks about, and not by a shuffle.
        ov::Cameras c;c.On(B,t);ov::Watch w;w.Authored(t+100);
        assert(run(w,c,walks,t+200,20000,0,at)==ov::Step::None&&run(w,c,walks,t+20200,3000,.02f,at)==ov::Step::None);
        w={};w.Authored(t+100);assert(run(w,c,walks,t+200,3000,1,at)==ov::Step::Lift&&at==ov::kWaitMs);}
    {   // The weapon is put away before the climb begins: no animation yet, so it gets kReadyMs.
        ov::Cameras c;c.On(A,t);ov::Watch w;w.Authored(t-500);auto s=walks;s.interaction=ov::kVentInteraction;
        assert(run(w,c,s,t,5000,0,at)==ov::Step::Lift&&at==ov::kReadyMs);}
    assert(ov::Ordinary(0xEADC18u)&&ov::Ordinary(0xEAC9D0u)&&!ov::Ordinary(0xEADB58u)&&!ov::Ordinary(0xEAE278u)&&!ov::Ordinary(0));      // standing, walking; authored, grabbed, none
    {   // Another device's interaction, another camera in the picture, an animation, no camera at all: never.
        ov::Cameras c;c.On(B,t);ov::Watch w;w.Authored(t);auto s=walks;s.interaction=0x93F931EAu;assert(run(w,c,s,t,30000,2,at)==ov::Step::None);
        s=walks;s.shown=false;assert(run(w,c,s,t,30000,2,at)==ov::Step::None);s=walks;s.movement=false;assert(run(w,c,s,t,30000,2,at)==ov::Step::None);
        assert(run(w,ov::Cameras{},walks,t,30000,2,at)==ov::Step::None);}
    {   // A normal end: `camera_deactivated` comes with it, the count starts anew with the next camera.
        ov::Cameras c;ov::Watch w;for(uint32_t n=0;n<20;++n){const uint32_t b=t+n*900;c.On(A,b);w.Authored(b+10);assert(w.See(c,walks,b+800)==ov::Step::None);c.Off(A);assert(w.See(c,walks,b+820)==ov::Step::None);}}
    {   // It does not go: again, harder, three times in all, then it is said once and left alone.
        ov::Cameras c;c.On(A,t);ov::Watch w;w.Authored(t+1);auto s=walks;s.interaction=ov::kVentInteraction;unsigned lifts=0,harder=0,given=0;
        for(uint32_t i=0;i<60000;i+=20){const auto r=w.See(c,s,t+20+i);lifts+=r==ov::Step::Lift;harder+=r==ov::Step::LiftHarder;given+=r==ov::Step::GiveUp;}
        assert(lifts==1&&harder==2&&given==1);}
    // An own animation without its `finished` is said once, with the action that took its place.
    {ov::Cut c;for(uint32_t i=0;i<1600;i+=20)assert(!c.See(true,ov::kEnterVent,A,0,t+i));c.Output(ov::kEnterVent,B,ov::kFinished);c.Output(ov::kEnterVent,A,ov::kStopped);
     unsigned said=0;for(uint32_t i=1600;i<4000;i+=20)said+=c.See(false,0,0,i<1700?0xEADC18u:ov::kMovement,t+i);
     assert(said==1&&c.cuts==1&&c.stopped&&!c.finished&&c.action==0xEADC18u&&c.seenAt-c.startedAt==1580);
     for(uint32_t i=5000;i<7000;i+=20)assert(!c.See(true,ov::kEnterVent,A,0,t+i));c.Output(ov::kEnterVent,A,ov::kFinished);
     for(uint32_t i=7000;i<9000;i+=20)assert(!c.See(false,0,0,ov::kMovement,t+i));assert(c.cuts==1);
     assert(!c.See(false,0,0,ov::kMovement,t+9100));}
    {ov::Cut c;unsigned said=0;for(uint32_t n=0;n<40;++n){c.See(true,0x1234u,n+1,0,t+n*1000);said+=c.See(false,0,0,ov::kMovement,t+n*1000+500);}      // loops that end by a stop
     assert(said==ov::kMostSaid&&c.cuts==40);c.See(true,ov::kEnterVent,A,0,t+50000);assert(c.See(false,0,0,ov::kMovement,t+50500));}
    // The vent's interaction is one of those that are freed when nothing animates their user.
    assert(aimp::own_interaction::Device(ov::kVentInteraction));
    std::puts("copy camera gate: ok");
    return 0;
}
