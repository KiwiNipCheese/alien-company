// Per-player NPC attack pacing (src/game/npc_attack_pacing.h): the copy's
// shadow of the director's pacing block follows retail's writers and the
// 335E50 reopen rule; 2D4410/2D44A0's answers with a given window; the victim
// episode tracker. Director values: D8 1, F4 0, F8 6, E4 1.1, E8 0.
#include "game/npc_attack_pacing.h"
#include <cassert>
#include <cmath>
#include <map>
namespace {
namespace ap=aimp::npc_attack_pacing;
constexpr uintptr_t Base=0x400000,Director=0x10000,Entries=0x20000,JoeA=0x30000,JoeB=0x31000,Alien=0x32000,Copy=0x40000,Local=0x50000,
    Action=0x60000;
std::map<uintptr_t,uint8_t> memory;
uint8_t Byte(uintptr_t at){const auto it=memory.find(at);return it==memory.end()?0:it->second;}
uint32_t Word(uintptr_t at){uint32_t v=0;for(unsigned i=0;i<4;++i)v|=uint32_t(Byte(at+i))<<(8*i);return v;}
void Put8(uintptr_t at,uint8_t v){memory[at]=v;}
void Put32(uintptr_t at,uint32_t v){for(unsigned i=0;i<4;++i)memory[at+i]=uint8_t(v>>(8*i));}
struct Row{uintptr_t agent,target,engaged;uint8_t token,pursue;};
void Entries3(const Row* rows,unsigned n){
    memory.clear();Put32(Director+ap::EntryArray,uint32_t(Entries));Put32(Director+ap::EntryCount,n);
    for(unsigned i=0;i<n;++i){const auto e=Entries+i*ap::EntryStride;Put32(e+ap::EntryAgent,uint32_t(rows[i].agent));
        Put32(e+ap::EntryTarget,uint32_t(rows[i].target));Put32(e+ap::EntryEngaged,uint32_t(rows[i].engaged));
        Put8(e+ap::EntryToken,rows[i].token);Put8(e+ap::EntryPursueToken,rows[i].pursue);}
}
bool Attack(uintptr_t attacker,uintptr_t target,bool open){return ap::Allowed(Director,attacker,target,false,open,Byte,Word);}
bool Pursue(uintptr_t attacker,uintptr_t target,bool open){return ap::Allowed(Director,attacker,target,true,open,Byte,Word);}
bool Near(float a,float b){return std::fabs(a-b)<1e-4f;}
}
int main(){
    // 1. The shadow is laid out at the director's offsets (the 2F3E24 gate hands it to 2F3CA0).
    ap::Shadow s{};ap::Reset(s);
    assert(s.windowOpen==1&&s.reopening==0&&s.grappleClock==0&&s.grappleSinceHit!=0&&s.attackers==0);
    const auto raw=reinterpret_cast<const uint8_t*>(&s);
    assert(raw[0xD8]==1&&*reinterpret_cast<const uint32_t*>(raw+0xF8)==1);

    // 2. Retail's writers, in a hit -> breather -> reopen cycle (E4 1.1, E8 0).
    ap::Hit(s,100.f,0x30000);                       // 26DA90: window shut, clock stamped
    assert(!s.windowOpen&&!s.reopening&&s.lastAttacker==0x30000&&s.grappleClock==100.f&&s.grappleSinceHit==0);
    ap::Frame(s,100.5f,1.1f,0.f);assert(!s.windowOpen);   // no reopen while the victim action runs
    ap::HitEnd(s,101.f,0x30000);                    // 25DDD0: breather starts
    assert(s.reopening&&!s.windowOpen&&s.closedAt==101.f);
    ap::Frame(s,102.f,1.1f,0.f);assert(!s.windowOpen&&s.reopening);       // 1.0 s
    ap::Frame(s,102.1f,1.1f,0.f);assert(!s.windowOpen);                   // exactly E4: retail needs '>'
    ap::Frame(s,102.15f,1.1f,0.f);assert(s.windowOpen&&!s.reopening);     // 1.15 s > 1.1 s
    // A grapple break: enter shuts it without a breather, the destructor starts one.
    ap::BreakBegin(s);assert(!s.windowOpen&&!s.reopening);
    ap::Frame(s,200.f,1.1f,0.f);assert(!s.windowOpen);
    ap::BreakEnd(s,200.f);assert(s.reopening&&s.closedAt==200.f);
    ap::Frame(s,201.2f,1.1f,0.f);assert(s.windowOpen);
    // The grapple clock is the copy's own: a break does not stamp it.
    assert(s.grappleClock==100.f&&s.grappleSinceHit==0);
    // 2F2AC0: a finished grapple (kind 1) stamps it with F8 1 (the 10 s interval); other kinds do not.
    ap::AttackFinished(s,150.f,0);assert(s.grappleClock==100.f&&s.grappleSinceHit==0);
    ap::AttackFinished(s,150.f,2);assert(s.grappleClock==100.f);
    ap::AttackFinished(s,150.f,1);assert(s.grappleClock==150.f&&s.grappleSinceHit==1);
    ap::Hit(s,160.f,0);assert(s.grappleClock==160.f&&s.grappleSinceHit==0);
    // F0 = min((n-1)*E4, E8): with a cap of 3 s and 3 attackers the next breather is 1.1 + 2.2 s.
    s.attackers=3;ap::Frame(s,300.f,1.1f,3.f);assert(Near(s.extraBreather,2.2f));
    s.attackers=5;ap::Frame(s,300.f,1.1f,3.f);assert(Near(s.extraBreather,3.f));
    s.attackers=1;ap::Frame(s,300.f,1.1f,3.f);assert(s.extraBreather==0);
    s.attackers=4;ap::Frame(s,300.f,1.1f,0.f);assert(s.extraBreather==0);  // the dump's E8 0
    ap::HitEnd(s,400.f,0);s.attackers=3;ap::Frame(s,400.f,1.1f,3.f);       // extra 2.2 s from now on
    ap::Frame(s,401.5f,1.1f,3.f);assert(!s.windowOpen);
    ap::Frame(s,403.4f,1.1f,3.f);assert(s.windowOpen);

    // 3. 2D4410 / 2D44A0 with a window: retail's answer for a local player.
    const Row rows[]={{JoeA,Copy,0,1,1},{JoeB,Copy,0,0,0},{JoeB,Local,0,1,1},{Alien,Copy,Copy,0,0}};
    Entries3(rows,4);
    assert(Attack(JoeA,Copy,true)&&!Attack(JoeA,Copy,false));       // token && window
    assert(!Attack(JoeB,Copy,true)&&!Attack(JoeB,Copy,false));      // no token
    assert(Attack(JoeB,Local,true)&&!Attack(JoeB,Local,false));     // B's second entry
    assert(Attack(Alien,Copy,false));                               // engaged with it: always
    assert(Attack(0x99999,Copy,false));                             // no entry: allowed (2D4446)
    assert(!Attack(JoeA,0,true));                                   // null target: refused (2D4419)
    assert(Pursue(JoeA,Copy,true)&&!Pursue(JoeA,Copy,false)&&!Pursue(JoeB,Copy,true));
    assert(Pursue(Alien,Copy,false)&&Pursue(0x99999,Copy,false));
    // 2D44A0 tests engaged-with before the target; 2D4410 needs the target first.
    const Row engagedOther[]={{JoeA,Local,Copy,0,0}};Entries3(engagedOther,1);
    assert(Pursue(JoeA,Copy,false));         // +3C == target although +30 differs
    assert(Attack(JoeA,Copy,false));         // no entry for (A, Copy): allowed
    unsigned engaged=0,tokens=0;
    Entries3(rows,4);ap::Engagement(Director,Copy,engaged,tokens,Byte,Word);assert(engaged==1&&tokens==1);
    ap::Engagement(Director,Local,engaged,tokens,Byte,Word);assert(engaged==0&&tokens==1);

    // 4. Victim kinds from the body's current action (body+36C, action+4 = body).
    memory.clear();Put32(Copy+0x36C,uint32_t(Action));Put32(Action+4,uint32_t(Copy));
    const std::pair<uint32_t,ap::Kind> kinds[]={{ap::HitVictimVt,ap::HitKind},{ap::GrappleVictimVt,ap::GrappleKind},
        {ap::KillVictimVt,ap::KillKind},{ap::BreakVt,ap::BreakKind},{0xEADC18,ap::None}};
    for(const auto& k:kinds){Put32(Action,uint32_t(Base+k.first));assert(ap::VictimKind(Base,Copy,Word)==k.second);}
    Put32(Action,uint32_t(Base+ap::GrappleVictimVt));Put32(Action+4,uint32_t(Local));assert(ap::VictimKind(Base,Copy,Word)==ap::None);
    assert(ap::VictimKind(Base,0,Word)==ap::None);

    // 5. Episodes: grapple+break is one episode; the gap runs from its end to the next start.
    ap::Victim v;ap::Rebind(v,Copy);
    ap::Observe(v,10.f,ap::None,true,0,0);
    ap::Observe(v,11.f,ap::GrappleKind,true,1,1);
    ap::Observe(v,15.f,ap::BreakKind,false,1,1);
    ap::Observe(v,17.f,ap::None,false,0,0);
    assert(v.episodes==1&&v.gaps==0&&v.lastEnd==17.f&&v.ring[0].kinds==((1<<ap::GrappleKind)|(1<<ap::BreakKind))&&v.ring[0].end==17.f);
    ap::Observe(v,17.5f,ap::None,false,0,1);
    ap::Observe(v,18.4f,ap::HitKind,true,2,1);       // 1.4 s later, two engaged
    assert(v.episodes==2&&v.gaps==1&&Near(v.minGap,1.4f)&&v.engagedMax==2&&v.ring[1].engagedMax==2&&v.ring[1].first==ap::HitKind);
    ap::Observe(v,19.f,ap::None,false,0,0);
    ap::Observe(v,19.3f,ap::GrappleKind,false,1,1);  // 0.3 s, window shut: counted
    assert(v.episodes==3&&v.gaps==2&&Near(v.minGap,0.3f)&&Near(v.maxGap,1.4f)&&v.closedStarts==1&&!v.ring[2].windowAtStart);
    // A different body starts over.
    ap::Rebind(v,Local);assert(v.episodes==0&&v.body==Local&&v.lastEnd<0);
    ap::Rebind(v,Local);ap::Observe(v,1.f,ap::HitKind,true,1,1);ap::Rebind(v,Local);assert(v.episodes==1);
    // The ring keeps the last EpisodeRing episodes.
    ap::Victim w;ap::Rebind(w,Copy);
    for(unsigned i=0;i<ap::EpisodeRing+5;++i){ap::Observe(w,float(i*10),ap::HitKind,true,1,1);ap::Observe(w,float(i*10+2),ap::None,true,0,0);}
    assert(w.episodes==ap::EpisodeRing+5&&w.gaps==ap::EpisodeRing+4&&Near(w.minGap,8.f));
    assert(w.ring[(w.episodes-1)%ap::EpisodeRing].start==float((ap::EpisodeRing+4)*10));
    return 0;
}
