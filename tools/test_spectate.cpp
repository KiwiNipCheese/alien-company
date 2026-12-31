// game/spectate_policy.h, net/spectate_wire.h, game/spectate_gate.h: downed players without a game.
#include "game/spectate_gate.h"
#include "game/spectate_policy.h"
#include "net/spectate_wire.h"
#include <cassert>
#include <cmath>
#include <cstdio>
#include <cstring>
using namespace aimp;
namespace sp=spectate;namespace sw=spectate_wire;
namespace {
void LedgerRules(){
    sp::Ledger l;
    assert(l.Lethal(1,false,false,100)==sp::Verdict::Refused&&!l.lane[1].down);      // the partner is dead: a death
    assert(l.Lethal(1,true,true,100)==sp::Verdict::Downed&&l.lane[1].serial==1&&l.lane[1].paired);
    assert(l.Lethal(1,true,false,140)==sp::Verdict::Absorbed&&l.lane[1].serial==1);  // the kill's second blow
    assert(l.Lethal(0,true,false,200)==sp::Verdict::Refused&&!l.lane[0].down);       // both down: game over
    assert(!l.Returned(1,2,300)&&!l.Returned(0,1,300)&&l.Returned(1,1,300)&&!l.Returned(1,1,301));
    assert(l.Shielded(1,300+sp::kGraceMs-1)&&!l.Shielded(1,300+sp::kGraceMs+1));
    assert(l.Lethal(1,true,false,400)==sp::Verdict::Absorbed&&!l.lane[1].down);      // the grace absorbs too
    assert(l.Lethal(1,true,false,300+sp::kGraceMs+1)==sp::Verdict::Downed&&l.lane[1].serial==2&&!l.lane[1].paired);
    const auto at=l.lane[1].downAt;
    assert(!l.Overdue(1,10000,at+10000)&&l.Overdue(1,10000,at+10000+sp::kPairedMaxMs+sp::kReturnSlackMs+1)&&!l.Overdue(0,0,at+900000));
    // The grace survives the tick counter's wrap.
    sp::Ledger w;assert(w.Lethal(0,true,false,0xFFFFFF00u)==sp::Verdict::Downed&&w.Returned(0,1,0xFFFFFFF0u));
    assert(w.Shielded(0,5)&&!w.Shielded(0,sp::kGraceMs));
}
// A friend on its way in ([net] arrival_protected).
void Arrives(){
    sp::Arrival a;assert(!a.Comes(0,false)&&a.Comes(0x1000,false)&&a.Comes(0x1000,false)&&!a.Comes(0x1000,true));   // there, not in play; then it plays
    assert(!a.Comes(0x1000,false));                                                   // its session ended: on its way out, as before
    assert(!a.Comes(0,false)&&a.Comes(0x1000,false));                                 // the next one, at the same address
    sp::Ledger l;l.Arrived(1,1000);assert(l.Shielded(1,1000+sp::kArrivalMs-1)&&!l.Shielded(1,1000+sp::kArrivalMs)&&!l.Shielded(0,1001)&&!l.lane[1].down);
    assert(l.Lethal(1,true,true,2000)==sp::Verdict::Absorbed&&!l.lane[1].serial&&l.Lethal(1,true,false,1000+sp::kArrivalMs)==sp::Verdict::Downed);
    sp::Ledger w;w.Arrived(1,0u-sp::kArrivalMs);assert(w.Shielded(1,0xFFFFFFFFu)&&!w.Shielded(1,2));
}
void Hiding(){
    // killOwns, deathBlow, concealed. A drag-out: only the blow its last leaf deals; elsewhere a concealed player's death stays.
    assert(sp::HidingAllows(false,false,false)&&!sp::HidingAllows(false,false,true)&&!sp::HidingAllows(true,false,true)&&!sp::HidingAllows(true,false,false));
    assert(sp::HidingAllows(true,true,true)&&sp::HidingAllows(true,true,false));
    // Its victim waits out the drag-out on its own machine, then the script's fade to black, and only then looks away.
    sp::Own o;sp::Own::In in;in.partner=in.down=in.pairedNow=true;in.downSerial=1;in.now=10;in.returnMs=1000;o.Step(in);
    in.now=2000;o.Step(in);assert(o.phase==sp::Phase::Falling);
    in.pairedNow=false;in.fading=true;in.now=2010;o.Step(in);assert(o.phase==sp::Phase::Falling);
    in.fading=false;in.dark=true;in.now=2110;o.Step(in);assert(o.phase==sp::Phase::Watching);
    // A fade that never ends holds nothing for good.
    sp::Own s;in={};in.partner=in.down=in.fading=true;in.downSerial=1;in.now=1;s.Step(in);in.now=1+sp::kPairedViewMs;s.Step(in);
    assert(s.phase==sp::Phase::Watching);
}
void OwnOrdinary(){
    {   // No timer (spectate_return_s = 0): down for hours, up at the word of a station or the key; the host waits for a report only after that word.
        assert(sp::ReturnMs(0)==sp::kNever&&sp::ReturnMs(-5)==sp::kNever&&sp::ReturnMs(8)==8000&&sp::ReturnMs(900)==600000);
        sp::Own n;sp::Own::In i;i.partner=i.down=i.point=true;i.downSerial=1;i.returnMs=sp::kNever;i.now=1000;n.Step(i);i.now=3000;n.Step(i);assert(n.phase==sp::Phase::Watching);
        for(const uint32_t at:{200000u,3600000u,3000000000u}){i.now=at;assert(!n.Step(i).teleport&&n.phase==sp::Phase::Watching);}
        i.released=true;i.now+=10;assert(n.Step(i).teleport&&n.phase==sp::Phase::Returning);
        sp::Ledger l;l.Lethal(1,true,false,1000);assert(!l.Overdue(1,sp::kNever,1000)&&!l.Overdue(1,sp::kNever,900000000u));
        assert(l.Release(1,5000000)&&!l.Overdue(1,sp::kNever,5070000)&&l.Overdue(1,sp::kNever,5000000+sp::kPairedMaxMs+sp::kReturnSlackMs+1));}
    sp::Own o;sp::Own::In in;in.returnMs=5000;in.partner=true;in.now=1000;
    assert(!o.Step(in).teleport&&o.phase==sp::Phase::Up);
    in.down=true;in.downSerial=1;o.Step(in);assert(o.phase==sp::Phase::Falling);
    in.now+=sp::kFallMs-1;o.Step(in);assert(o.phase==sp::Phase::Falling);
    in.now+=1;o.Step(in);assert(o.phase==sp::Phase::Watching);
    in.now+=4999;in.point=true;assert(!o.Step(in).teleport);
    in.now+=1;in.point=false;assert(!o.Step(in).teleport&&o.phase==sp::Phase::Watching);   // waits for a point
    in.now+=2000;in.point=true;assert(o.Step(in).teleport&&o.phase==sp::Phase::Returning);
    in.move=sp::Own::In::Move::Busy;assert(!o.Step(in).finished);
    in.move=sp::Own::In::Move::Failed;assert(o.Step(in).teleport&&o.attempts==2);
    in.move=sp::Own::In::Move::Done;const auto r=o.Step(in);assert(r.finished&&o.phase==sp::Phase::Up&&o.done==1);
    assert(!o.Step(in).finished&&o.phase==sp::Phase::Up);        // the same serial never downs twice
    in.downSerial=2;in.move=sp::Own::In::Move::Idle;o.Step(in);assert(o.phase==sp::Phase::Falling);
    in.partner=false;assert(o.Step(in).finished&&o.done==2);     // the partner left: up where it is
}
void PartnerGoesInAKill(){      // a vent trap takes this player, and the partner's session ends in the same moment
    const uint32_t starts[]={1000u,0xFFFFFF00u};
    for(const uint32_t t:starts){sp::Own o;sp::Own::In in;in.partner=in.down=true;in.downSerial=1;in.now=t;o.Step(in);assert(o.phase==sp::Phase::Falling);
        in.partner=false;in.scripted=true;in.now=t+33;assert(!o.Step(in).finished);                       // the reaction is not there yet
        in.now=t+100;in.killHeld=true;assert(!o.Step(in).finished);in.now=t+1500;assert(!o.Step(in).finished);
        in.killHeld=false;in.now=t+1600;assert(o.Step(in).finished&&o.done==1);
        in.downSerial=2;in.partner=true;in.now=t+9000;o.Step(in);in.partner=false;in.killHeld=true;       // it never lets go: not for ever
        bool up=false;uint32_t at=t+9033;for(;!up&&at-t<30000;at+=33){in.now=at;up=o.Step(in).finished;}
        assert(up&&at-(t+9033)>=sp::kKillLetGoMs&&at-(t+9033)<sp::kKillLetGoMs+100);
        in.downSerial=3;in.partner=true;in.now=t+40000;o.Step(in);in.partner=in.killHeld=in.scripted=false;in.now=t+40033;assert(o.Step(in).finished);}   // an ordinary blow: at once
}
void ViewsKept(){
    sp::KeptView k;assert(!k.Step(false,false,.3f)&&k.Step(true,false,.3f)&&k.yaw==.3f);
    assert(k.Step(true,false,-.9f)&&k.yaw==.3f&&k.Step(false,true,.7f)&&k.yaw==.3f&&!k.Step(false,false,.7f));        // whatever turned it meanwhile
    assert(k.Step(true,false,-.2f)&&k.yaw==-.2f&&k.Step(false,true,0)&&k.Step(false,true,.5f)&&k.yaw==.5f);            // the next one, and one that got up without watching
    const float bad=std::nanf("");assert(k.Step(true,false,bad)&&k.yaw==0);
}
void Stations(){
    sp::Ledger l;assert(!l.Release(0)&&!l.Release(1));                                  // nobody is down
    assert(l.Lethal(0,true,false,100)==sp::Verdict::Downed&&!l.lane[0].released);
    assert(!l.Release(1)&&l.Release(0)&&!l.Release(0)&&l.lane[0].released);              // once per fall
    assert(l.Returned(0,1,200)&&l.Lethal(0,true,false,200+sp::kGraceMs+1)==sp::Verdict::Downed&&!l.lane[0].released);
    // Long before the timer, but never before the fall has been seen, nor without room.
    sp::Own o;sp::Own::In in;in.returnMs=180000;in.partner=in.down=in.released=true;in.downSerial=1;in.now=10;in.point=true;
    assert(!o.Step(in).teleport&&o.phase==sp::Phase::Falling);in.now+=sp::kFallMs;assert(!o.Step(in).teleport&&o.phase==sp::Phase::Watching);
    in.point=false;in.now++;assert(!o.Step(in).teleport);in.point=true;in.now++;assert(o.Step(in).teleport);
    // The friend's save: when the host stands again, in the same world, not much later, once.
    sp::StationSave s;assert(!s.Due(true,7,1));s.Ask(0x1F318D6C,7,1000);assert(!s.Due(false,7,2000)&&s.Due(true,7,3000)&&!s.Due(true,7,3001)&&s.parent==0x1F318D6C);
    s.Ask(5,7,1000);assert(!s.Due(true,8,1001)&&!s.pending);s.Ask(5,7,1000);assert(!s.Due(true,7,1001+sp::kStationSaveWaitMs)&&!s.pending);
    sw::Notice c;c.stream=5;c.sequence=1;c.station=2;assert(!sw::Valid(c));c.stationParent=9;uint8_t b[sw::Bytes]{};
    sw::Notice m;assert(sw::Encode(c,b,sizeof(b))&&sw::Decode(b,sizeof(b),m)&&m.station==2&&m.stationParent==9);
    sw::Notice h;h.host=true;h.stream=5;h.sequence=1;h.flags=sw::HostReleased;assert(!sw::Valid(h));h.flags|=sw::HostDown;h.serial[0]=1;assert(sw::Valid(h));
    h.flags=sw::HostDown|sw::ClientReleased;assert(!sw::Valid(h));
}
void OwnPaired(){
    sp::Own o;sp::Own::In in;in.partner=true;in.now=50;in.down=in.downPaired=true;in.downSerial=7;in.returnMs=0;
    o.Step(in);in.now+=sp::kPairedBeginMs-1;o.Step(in);assert(o.phase==sp::Phase::Falling);   // the grab is on its way
    in.pairedNow=true;in.now+=10;o.Step(in);in.now+=2000;o.Step(in);assert(o.phase==sp::Phase::Falling);
    in.pairedNow=false;in.now+=10;o.Step(in);assert(o.phase==sp::Phase::Watching);
    // The kill's fade to black ends the show early.
    sp::Own k;in={};in.partner=in.down=in.pairedNow=in.downPaired=true;in.downSerial=1;in.now=10;k.Step(in);in.now=2000;k.Step(in);
    assert(k.phase==sp::Phase::Falling);in.dark=true;in.now=2001;k.Step(in);assert(k.phase==sp::Phase::Watching);
    // A long one is watched from outside after kPairedViewMs, and the body waits for its end; failed placements end
    // where it fell.
    sp::Own s;in={};in.partner=true;in.down=in.pairedNow=true;in.downSerial=1;in.now=1;s.Step(in);
    in.now=sp::kPairedViewMs;s.Step(in);assert(s.phase==sp::Phase::Falling);
    in.now++;s.Step(in);assert(s.phase==sp::Phase::Watching);
    in.returnMs=0;in.point=true;in.now++;assert(!s.Step(in).teleport&&s.phase==sp::Phase::Watching);
    in.pairedNow=false;in.now++;assert(s.Step(in).teleport);in.move=sp::Own::In::Move::Failed;
    assert(s.Step(in).teleport&&s.Step(in).teleport&&s.Step(in).finished&&s.attempts==sp::kReturnAttempts);
}
void OrbitMoves(){
    sp::Orbit o;o.Start(0,false);assert(std::fabs(std::fabs(o.yaw)-3.14159f)<1e-3f);
    float at[3];o.Offset(2,at);assert(at[2]<-1.9f&&at[1]>0.3f&&std::fabs(at[0])<1e-3f);        // behind and above
    o.Collide(true,1.0f,0.016f);assert(std::fabs(o.distance-(1.0f-sp::Orbit::Skin))<1e-4f);    // in at once
    o.Collide(false,0,0.1f);assert(std::fabs(o.distance-(1.0f-sp::Orbit::Skin+0.2f))<1e-4f);   // out at 2 m/s
    o.Collide(true,0.1f,0.016f);assert(o.distance==sp::Orbit::Near);
    for(int i=0;i<200;++i)o.Collide(false,0,0.1f);assert(o.distance==sp::Orbit::Far);
    // Looking holds the view; left alone it swings back behind the partner.
    o.Follow(1.0f,-0.3f,true,0,false,1.5f,0.1f);assert(std::fabs(o.yaw-1.0f)<1e-5f);
    for(int i=0;i<100;++i)o.Follow(o.yaw,o.pitch,false,0,false,1.5f,0.1f);
    assert(std::fabs(sp::Wrap(o.yaw-3.14159265f))<0.01f);
    o.Follow(o.yaw,-9,true,0,false,0.45f,0.1f);assert(o.pitch==sp::Orbit::MinPitch&&o.height<1.5f);
    o.Follow(NAN,NAN,true,NAN,false,1.f,NAN);assert(std::isfinite(o.yaw)&&std::isfinite(o.pitch)&&std::isfinite(o.height));
    assert(std::fabs(sp::Wrap(7.f)-(7.f-6.28318531f))<1e-5f&&std::fabs(sp::Wrap(-4.f)-(6.28318531f-4.f))<1e-5f);
}
void Wire(){
    sw::Notice n;n.host=true;n.flags=sw::ClientDown|sw::ClientPaired|sw::ClientShield;n.phase=2;n.stream=0x1122334455667788ull;n.sequence=9;
    n.serial[0]=3;n.serial[1]=4;n.done=3;n.ms=77;
    uint8_t b[sw::Bytes]{};assert(sw::Encode(n,b,sizeof(b))==sw::Bytes);
    sw::Notice m;assert(sw::Decode(b,sw::Bytes,m)&&m.host&&m.flags==n.flags&&m.phase==2&&m.stream==n.stream&&m.serial[0]==3&&m.serial[1]==4&&m.done==3&&m.ms==77);
    const unsigned bad[]={0,4,5,6,7,36,44};for(unsigned i:bad){auto c=b[i];b[i]=0xFF;assert(!sw::Decode(b,sw::Bytes,m));b[i]=c;}
    assert(!sw::Decode(b,sw::Bytes-1,m)&&!sw::Encode(n,b,sw::Bytes-1));
    n.flags=sw::HostDown|sw::ClientDown;assert(!sw::Encode(n,b,sizeof(b)));          // never both
    n.flags=sw::HostDown;n.serial[0]=0;assert(!sw::Encode(n,b,sizeof(b)));
    sw::Notice c;c.stream=5;c.sequence=1;c.phase=1;c.done=2;assert(sw::Encode(c,b,sizeof(b)));
    c.flags=sw::ClientDown;assert(!sw::Encode(c,b,sizeof(b)));                       // only the host decides
    sw::Receiver r;c.flags=0;assert(r.Admit(c)&&!r.Admit(c));c.sequence=3;assert(r.Admit(c));c.sequence=2;assert(!r.Admit(c));
    c.stream=6;assert(r.Admit(c));
}
bool Keep(uintptr_t body,uint32_t,uint32_t maximum,uint32_t& keep){keep=maximum/2;return body==16;}
void Gate(){
    uint32_t keep=0;assert(!spectate_gate::Lethal(16,1,1000,keep)&&!spectate_gate::Shielded(0)&&!spectate_gate::InputHeld(0));
    spectate_gate::lethal=&Keep;assert(spectate_gate::Lethal(16,1,1000,keep)&&keep==500&&!spectate_gate::Lethal(32,1,1000,keep));
    spectate_gate::shielded[1]=32;assert(spectate_gate::Shielded(32)&&!spectate_gate::Shielded(16)&&!spectate_gate::Shielded(0));
    assert(!spectate_gate::GrabSpent(32,50000));spectate_gate::downAt[1]=1001;
    assert(!spectate_gate::GrabSpent(32,1001+spectate_gate::GrabPlayMs-1)&&spectate_gate::GrabSpent(32,1001+spectate_gate::GrabPlayMs));
    assert(!spectate_gate::GrabSpent(16,50000)&&!spectate_gate::GrabSpent(0,50000)&&!spectate_gate::GrabSpent(32,1000));
    // The kill has been shown (the player watches): the grab is spent sooner. Not before it is down, nor by a clock read a moment earlier.
    spectate_gate::watchAt[1]=3001;assert(!spectate_gate::GrabSpent(32,3000)&&!spectate_gate::GrabSpent(32,3001+spectate_gate::GrabWatchedMs-1)&&spectate_gate::GrabSpent(32,3001+spectate_gate::GrabWatchedMs));
    spectate_gate::downAt[1]=0;assert(!spectate_gate::GrabSpent(32,9000));spectate_gate::downAt[1]=1001;spectate_gate::watchAt[1]=0;
    assert(!spectate_gate::GrabSpent(32,1001+spectate_gate::GrabPlayMs,spectate_gate::AlienPlayMs)&&spectate_gate::GrabSpent(32,1001+spectate_gate::AlienPlayMs,spectate_gate::AlienPlayMs));
    assert(spectate_gate::AlienPlayMs>11800&&spectate_gate::AlienPlayMs<sp::kPairedViewMs);
    assert(spectate_gate::GrabPlayMs<sp::kPairedViewMs);     // the host lets go before the victim's view gives up
    spectate_gate::inputHeld=16;assert(spectate_gate::InputHeld(16)&&!spectate_gate::InputHeld(32));
}
}
namespace {
void GameOvers(){
    using G=sp::GameOver;
    // allowed, host, otherAlive, killOwns, deathBlow, concealed, otherDown
    assert(G::Takes(true,true,true,false,false,false,true)&&G::Takes(true,false,true,false,false,false,true));      // both down, either order
    assert(!G::Takes(true,true,true,false,false,false,false)&&!G::Takes(true,false,true,false,false,false,false));  // one of them: the ledger downs it
    assert(G::Takes(true,true,true,false,false,true,false)&&!G::Takes(true,false,true,false,false,true,false));     // in a cupboard: the host's only
    assert(!G::Takes(true,true,true,true,false,true,true)&&G::Takes(true,true,true,true,true,true,true));           // a drag-out: its last blow only
    assert(!G::Takes(true,true,true,true,true,true,false));                                                         // ... which downs a player whose partner is up
    assert(!G::Takes(false,true,true,false,false,false,true)&&!G::Takes(true,true,false,false,false,false,true));   // off, or the partner is dead
    G g;G::In in;in.now=1000;in.generation=4;assert(!g.Step(in)&&!g.active);
    g.Begin(4,1000);g.Begin(9,1200);assert(g.active&&g.count==1&&g.generation==4&&g.at==1000);
    in.now=1000+sp::kGameOverShowMs-1;assert(!g.Step(in));++in.now;in.paired=true;assert(!g.Step(in));               // the grab plays to its end
    in.now=1000+sp::kPairedViewMs;assert(g.Step(in));g.Answer(false,in.now);assert(!g.Step(in)&&!g.asked);          // refused: again a second later
    in.now+=1000;in.paired=false;assert(g.Step(in));g.Answer(true,in.now);assert(g.asked);
    in.loading=true;in.now+=200000;assert(!g.Step(in)&&g.active);                                                   // held for the copy, then read
    in.loading=false;in.now+=sp::kGameOverLoadMs;assert(!g.Step(in)&&g.active);in.generation=5;assert(!g.Step(in)&&!g.active&&!std::strcmp(g.reason,"loaded"));
    g.Begin(5,in.now);assert(g.count==2&&!g.asked);in.now+=sp::kGameOverAskMs+1;assert(!g.Step(in)&&!g.active&&!std::strcmp(g.reason,"no_save_to_load"));
    g.Begin(5,in.now);in.now+=sp::kGameOverShowMs;assert(g.Step(in));g.Answer(true,in.now);in.now+=sp::kGameOverLoadMs+1;assert(!g.Step(in)&&!g.active&&g.ends==3);
    // An Alien's kill: asked for as soon as its fade is black, never before the blow has been shown, and after 8 s without any fade.
    G k;G::In n;k.Begin(1,1000);n.generation=1;n.paired=true;n.now=1000+sp::kGameOverShowMs-1;n.dark=true;assert(!k.Step(n));n.dark=false;n.now=1000+3600;assert(!k.Step(n));n.dark=true;assert(k.Step(n));
    G q;q.Begin(1,1000);n.dark=false;n.now=1000+sp::kPairedViewMs-1;assert(!q.Step(n));++n.now;assert(q.Step(n));
    // The tick counter's wrap.
    G w;w.Begin(1,0xFFFFFF00u);G::In v;v.generation=1;v.now=0xFFFFFF00u+100;assert(!w.Step(v));v.now=0xFFFFFF00u+sp::kGameOverShowMs;assert(w.Step(v));
}
}
// A host without a partner: a real death asks for the last save after 3 s, once per 10 s, never while a load is under way; and the wrap of the clock.
void DeadHosts(){
    const uint32_t starts[]={1000u,0xFFFFF000u};
    for(const uint32_t from:starts){
        sp::DeadHost d;assert(!d.Step(false,false,from));
        assert(!d.Step(true,false,from)&&!d.Step(true,false,from+sp::kDeadShowMs-1)&&d.Step(true,false,from+sp::kDeadShowMs)&&d.asks==1);
        assert(!d.Step(true,false,from+sp::kDeadShowMs+1)&&d.Step(true,false,from+sp::kDeadShowMs+sp::kDeadAgainMs)&&d.asks==2);
        const uint32_t t=from+20000;assert(!d.Step(true,true,t)&&!d.Step(true,false,t+60000)&&!d.Step(true,false,t+60000+sp::kDeadShowMs-1)&&d.Step(true,false,t+60000+sp::kDeadShowMs));
        assert(!d.Step(false,false,t+70000)&&!d.Step(true,false,t+70001));}
    // The host's own outcome alone is taken like the second of two; a drag-out plays to its last blow first.
    assert(sp::GameOver::Takes(true,true,true,false,false,false,true)&&!sp::GameOver::Takes(true,true,true,true,false,false,true)&&sp::GameOver::Takes(true,true,true,true,true,false,true));
}
// A wall, by its plane: n.p = d. The body falls where there is room; a ray that cannot be cast leaves it on its back.
void FallsWhereThereIsRoom(){
    const float root[3]={1,2,3};
    const auto room=[&](float yaw,float nx,float nz,float d){return sp::RoomToFall(root,yaw,[&](const float* a,const float* b,float& fraction,bool& hit){
        assert(a[1]==root[1]+0.45f&&b[1]==a[1]);const float to=(b[0]-root[0])*nx+(b[2]-root[2])*nz;
        hit=to>=d;fraction=hit?d/to:1;return true;});};
    for(const float yaw:{0.f,0.7f,-2.f}){
        const float bx=-std::sin(yaw),bz=-std::cos(yaw);                                      // its back
        assert(room(yaw,bx,bz,5)==0);const float spin=room(yaw,bx,bz,0.6f);assert(spin!=0);     // a wall behind it: not onto its back
        const float a=yaw+3.14159265f+spin;assert((std::sin(a)*bx+std::cos(a)*bz)*sp::kFallM<0.6f);
        assert(sp::RoomToFall(root,yaw,[](const float*,const float*,float&,bool&){return false;})==0);
    }
    assert(sp::RoomToFall(root,0,[](const float* a,const float* b,float& f,bool& hit){hit=true;f=b[0]>a[0]+1?0.9f:0.2f;return true;})!=0);   // walls all round: the widest
}
void LeftKills(){       // the friend's session ends while the Alien has the downed host
    using D=sp::LeftKill::Do;sp::LeftKill k;assert(k.Step(false,true,1000)==D::None);           // not alone: its row ends it
    unsigned cuts=0,forced=0;for(uint32_t t=1000;t<4000;t+=16){const auto d=k.Step(true,true,t);cuts+=d==D::Cut;forced+=d==D::Force;}
    assert(cuts==1&&forced==3&&k.Clears(true,8000)&&!k.Clears(false,8000)&&!k.Clears(true,9100));
    assert(k.Step(true,false,4000)==D::None&&k.Step(true,true,5000)==D::Cut&&k.count==2);       // out of it; one that had begun just before
    assert(k.Step(false,false,6000)==D::None&&!k.Clears(true,6000));}
void BackOnItsFeet(){       // struck while the other one is getting up (a game over)
    using V=sp::Verdict;const uint32_t starts[]={1000u,0xFFFFF000u};
    for(const uint32_t t:starts)for(unsigned first=0;first<2;++first){
        const unsigned second=first^1;sp::Ledger l;assert(l.Lethal(first,true,false,t)==V::Downed);
        assert(l.Lethal(second,true,false,t+5000)==V::Refused&&l.LeftOut(t+5000,false)==2);                    // it lies there: nobody is left
        assert(l.Release(first,t+6000)&&l.AboutUp(first,t+6236)&&!l.NobodyLeft(first,t+6236));
        assert(l.Lethal(second,true,false,t+6236)==V::Downed&&!l.Stranded(t+6236));                            // told to stand up 0.24 s ago: one down, one up
        // The wire names one of them. The host's own return needs no word; the friend's is named until it is on its way, it reads its release there.
        assert(l.LeftOut(t+6300,false)==0&&l.LeftOut(t+6300,true)==(first==0?0u:1u));
        assert(l.Returned(first,1,t+7600)&&!l.lane[first].backAt&&l.lane[second].down&&!l.Stranded(t+90000)&&l.LeftOut(t+7600,true)==2);
        assert(l.Lethal(first,true,false,t+7600+sp::kGraceMs+1)==V::Refused);                                  // and now the other one lies there
        sp::Ledger s;assert(s.Lethal(first,true,false,t)==V::Downed);s.Back(first,t+100);s.Back(first,t+5000);  // the first word counts
        assert(s.Lethal(second,true,false,t+200)==V::Downed&&!s.Stranded(t+100+sp::kBackMs-1)&&s.Stranded(t+100+sp::kBackMs));   // it never came: game over after all
        s.Back(second,t+9000);assert(!s.Stranded(t+9001));
    }
    sp::Ledger n;n.Back(0,5);assert(!n.lane[0].backAt&&!n.AboutUp(0,5));                                       // nobody is down
}
void Scripted(){            // the level's own game over (an innocent was killed), and a host whose world must not stand still
    using S=sp::Scripted;sp::ScriptedView v;assert(sp::ScriptedAnswer(v)==S::Native);                        // a game alone: retail
    v.host=true;assert(sp::ScriptedAnswer(v)==S::Native);v.allowed=true;assert(sp::ScriptedAnswer(v)==S::Host);v.ownKill=true;assert(sp::ScriptedAnswer(v)==S::Host);
    v={};v.alone=true;assert(sp::ScriptedAnswer(v)==S::Alone);
    v={};v.client=true;assert(sp::ScriptedAnswer(v)==S::Drop);v.ownKill=true;assert(sp::ScriptedAnswer(v)==S::TellHost);v.alone=true;assert(sp::ScriptedAnswer(v)==S::TellHost);
    sp::GameOver g;g.Begin(4,1000,true);assert(g.scripted&&g.active);g.Begin(4,1100);assert(g.scripted&&g.count==1);   // a blow in the same moment changes nothing
    sp::GameOver::In in;in.now=1000+sp::kGameOverShowMs;in.generation=5;assert(!g.Step(in)&&!g.active);g.Begin(5,9000);assert(!g.scripted);
    sw::Notice c;c.stream=5;c.sequence=1;c.gameOver=3;uint8_t b[sw::Bytes]{};sw::Notice m;assert(sw::Encode(c,b,sizeof(b))&&sw::Decode(b,sizeof(b),m)&&m.gameOver==3);
    assert(sw::Get(b+44,4)==3);c.host=true;assert(!sw::Valid(c));}                                            // only a friend says it
int main(){FallsWhereThereIsRoom();DeadHosts();BackOnItsFeet();Scripted();GameOvers();LedgerRules();Arrives();Hiding();OwnOrdinary();OwnPaired();PartnerGoesInAKill();ViewsKept();Stations();OrbitMoves();LeftKills();Wire();Gate();std::puts("spectate: ok");return 0;}
