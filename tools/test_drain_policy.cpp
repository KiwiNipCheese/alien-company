// No holder keeps a level change for longer than some seconds (src/net/drain_policy.h).
#include "net/drain_policy.h"
#include <cassert>
#include <cstdio>
#include <vector>
using namespace aimp::drain_policy;
// Steps of `frame` ms with one holder; the times at which something was done.
struct Done {Act act;uint32_t at;};
std::vector<Done> Run(Drain& d,const char* holder,uint32_t& now,uint32_t frame,uint32_t ms){
    std::vector<Done> out;for(uint32_t t=0;t<ms;t+=frame){now+=frame;if(const auto a=d.Step(holder,now);a!=Act::Wait)out.push_back({a,now});}return out;
}
int main(){
    {   // npc_or_alien, 6.8 ms a frame, without an end. The friend's game was started again after 15 s, the host stood in the dark.
        Drain d;uint32_t now=1004271187;assert(d.Step("npc_or_alien",now)==Act::Wait);const auto from=now;const auto done=Run(d,"npc_or_alien",now,7,20000);
        assert(done.size()==3&&done[0].act==Act::Forget&&done[1].act==Act::LetGo&&done[2].act==Act::Abandon);
        assert(done[0].at-from<kForgetMs+20&&done[1].at-from<kLetGoMs+20&&done[2].at-from<kAbandonMs+20);
    }
    {   // An ordinary drain: nothing is done.
        Drain d;uint32_t now=5;for(const char* h:{"npc_or_alien","equipment","partner_copy_body",""})assert(Run(d,h,now,16,300).empty());
    }
    {   // Forgetting helped: the next holder has its own time, the body is let go once.
        Drain d;uint32_t now=5;assert(Run(d,"tools",now,16,2100).size()==1);assert(Run(d,"equipment",now,16,1900).empty());
        const auto more=Run(d,"equipment",now,16,1400);assert(more.size()==2&&more[1].act==Act::LetGo);
        const auto last=Run(d,"scripted_or_falling_body",now,16,3300);assert(last.size()==1&&last[0].act==Act::Forget);
    }
    {   // Holders that take turns come to an end as well.
        Drain d;uint32_t now=5;unsigned abandoned=0;for(int i=0;i<40;++i)for(const auto& a:Run(d,i%2?"doors":"tools",now,16,500))abandoned+=a.act==Act::Abandon;
        assert(abandoned==1&&now<21000);
    }
    {   // A PC that stands still has not waited for anybody; the session clock does not run while paused.
        Drain d;uint32_t now=5;d.Step("equipment",now);for(int i=0;i<7;++i){now+=30000;assert(d.Step("equipment",now)==Act::Wait);}
        now+=250;assert(d.Step("equipment",now)==Act::Forget);for(int i=0;i<100;++i)assert(d.Step("equipment",now)==Act::Wait);
    }
    {   // A grab: never left behind while it can still be cut short (after 5 s, and both games hung), nor waited for without an end.
        for(const char* grab:{"attacker_action_current","victim_action_current","row_in_native_phase","npc_grab"}){
            Drain d;uint32_t now=5;unsigned abandoned=0;for(const auto& a:Run(d,grab,now,16,kGrabMs-100))abandoned+=a.act==Act::Abandon;assert(!abandoned);
            for(const auto& a:Run(d,grab,now,16,300))abandoned+=a.act==Act::Abandon;assert(abandoned==1);}
        Drain d;uint32_t now=5;Run(d,"attacker_action_current",now,16,1200);assert(Run(d,"",now,16,300).empty()&&!d.abandoned);      // cut short: an ordinary drain
        {   // It stands: asked again every kGrabMs. When it is over, what comes next gets its own time and may still be left behind.
            Drain s;uint32_t t=5;unsigned asked=0;for(const auto& a:Run(s,"npc_grab",t,16,3*kGrabMs+500))asked+=a.act==Act::Abandon;assert(asked==3&&!s.abandoned);
            unsigned left=0;for(const auto& a:Run(s,"npc_replicas",t,16,kAbandonMs-200))left+=a.act==Act::Abandon;assert(!left);
            for(const auto& a:Run(s,"npc_replicas",t,16,400))left+=a.act==Act::Abandon;assert(left==1&&s.abandoned);}
        assert(!Grab("npc_or_alien")&&!Grab("twin_body_stays")&&!Grab(""));
    }
    static_assert(kMostMs<=kGrabMs&&kGrabMs<15000);
    static_assert(kForgetMs<kLetGoMs&&kLetGoMs<kAbandonMs&&kAbandonMs<kMostMs&&kMostMs<15000);   // relaunch_model.h remoteRestartMs
    std::puts("drain: forgotten, let go, left behind, turns and stalls PASS");return 0;
}
