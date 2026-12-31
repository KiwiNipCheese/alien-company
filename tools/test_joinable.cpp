// What keeps a host joinable (src/net/joinable_policy.h): the rest of the last copy, the features' leftovers, who is told what.
#include "net/joinable_policy.h"
#include <cassert>
#include <cstdio>
#include <cstring>
using namespace aimp;using namespace aimp::joinable;using R=FullPlayerCopyRest;
int main(){
    {   // The copy.
        Copy c;c.generation=2;assert(Rest(c)==R::None);                                     // never had one
        c.deathLatched=true;assert(Rest(c)==R::Abandon);c.deathLatched=false;
        c.of=1;c.used=true;assert(Rest(c)==R::NewWorld);                                    // its world is gone: that used to be for good
        c.carried=true;assert(Rest(c)==R::NewWorld);                                        // not retired: nothing was carried
        c.used=false;c.retired=true;assert(Rest(c)==R::None);c.carried=false;assert(Rest(c)==R::NewWorld);   // the host alone loaded a level
        c.generation=0;assert(Rest(c)==R::Retiring);c.generation=2;
        c.active=true;assert(Rest(c)==R::None);c.active=false;
        c.of=2;assert(Rest(c)==R::None);c.without=true;assert(Rest(c)==R::Abandon);c.without=false;
        c.used=true;assert(Rest(c)==R::Retiring);                                           // the body is there, or was never seen: never abandoned
        c.failed=true;c.waitedMs=10000000;assert(Rest(c)==R::Retiring);
        c.goneMs=kGoneMs-1;assert(Rest(c)==R::Retiring);c.goneMs=kGoneMs;assert(Rest(c)==R::Abandon);
        c.failed=false;assert(Rest(c)==R::Retiring);c.goneMs=kPendingMs;assert(Rest(c)==R::Abandon);
        c.ready=true;assert(Rest(c)==R::Retiring);c.goneMs=2*kPendingMs;assert(Rest(c)==R::Abandon);
    }
    {   // The features: forgotten after 20 s, or at once when their world is gone; waived after 40 s, the copy's body never.
        Owners o;uint32_t t=1000;using A=Owners::Act;
        assert(o.Step("",false,1,true,t)==A::Wait&&!o.since);
        assert(o.Step("doors",false,1,true,t)==A::Wait);t+=kForgetMs-1;assert(o.Step("tools",false,1,true,t)==A::Wait);   // the whole wait counts
        t+=1;assert(o.Step("tools",false,1,true,t)==A::Forget);assert(o.Step("tools",false,1,true,t+1)==A::Wait);
        t+=kWaiveMs-kForgetMs;assert(o.Step("tools",true,1,true,t)==A::Wait);assert(o.Step("tools",false,1,true,t)==A::Waive);
        assert(o.Step("",false,1,true,t)==A::Wait&&!o.forgotten);
        assert(o.Step("thrown_items",false,1,true,t)==A::Wait);assert(o.Step("thrown_items",false,2,false,t+10)==A::Wait);   // the new world is still being made
        assert(o.Step("thrown_items",false,2,true,t+20)==A::Forget);
        Owners zero;assert(zero.Step("x",false,1,true,0)==A::Wait&&zero.since==1);
    }
    {   // A cause is said once, after five seconds, and again when it is another one.
        Said s;assert(!s.Due("hiding",100)&&!s.Due("hiding",100+Said::kSayMs-1)&&s.Due("hiding",100+Said::kSayMs)&&!s.Due("hiding",999999));
        assert(!s.Due("doors",1000000)&&s.Due("doors",1000000+Said::kSayMs)&&!s.Due("",2000000)&&!s.Due("doors",2000001)&&s.Due("doors",2000001+Said::kSayMs));
        assert(!s.Due(nullptr,1));
    }
    {   // The friend's process: one that never spoke is judged by the old rules; a tick that wrapped counts on.
        assert(FriendThere(0,false,5000000)&&FriendThere(1000,true,1000+kBeatSilentMs)&&!FriendThere(1000,true,1001+kBeatSilentMs));
        assert(FriendThere(0xFFFFFF00u,true,0x100)&&FriendThere(2000,true,1500));
        assert(kBeatSilentMs>=10*kBeatMs);
    }
    {   // A friend that is thrown out comes back four times in ten minutes; then its game starts again, until the first of them is ten minutes old.
        ComeBacks c;uint32_t t=0xFFFFF000u;for(unsigned i=0;i<ComeBacks::kMost;++i){assert(c.May(t));c.Take(t);t+=1000;}
        assert(!c.May(t)&&!c.May(0xFFFFF000u+ComeBacks::kWindowMs-1)&&c.May(0xFFFFF000u+ComeBacks::kWindowMs));
        c.Take(0xFFFFF000u+ComeBacks::kWindowMs);assert(c.count==5&&!c.May(0xFFFFF000u+ComeBacks::kWindowMs+1)&&c.May(0xFFFFF000u+ComeBacks::kWindowMs+1000));
    }
    // The patiences fit into one attempt: bodies, equipment, five features, the NPCs.
    static_assert(kEquipmentPatienceMs+5*kFeaturePatienceMs+2*kFeaturePatienceMs<130000);
    static_assert(kForgetMs<kLetGoMs&&kLetGoMs<kNeedsLoadMs&&kForgetMs<kWaiveMs);
    assert(!AttemptPauseMs(0)&&AttemptPauseMs(1)==2000&&AttemptPauseMs(99)==20000);
    std::puts("joinable: copy, leftovers, causes, beat and patiences PASS");return 0;
}
