// Host begin journal for generic NPC paired rows (net/npc_paired_journal.h):
// what the native capture keeps, and what the channel sends to one peer.
#include "net/npc_paired_journal.h"
#include "net/npc_paired_leftover.h"
#include "net/npc_paired_given_up.h"
#include <cassert>
#include <crtdbg.h>
#include <cstdio>
#include <cstdlib>

namespace {
using namespace aimp;
using Phase=npc_paired::Phase;using Event=npc_paired::Event;
namespace j=npc_paired_journal;

Event State(uint64_t action,uint32_t sequence,Phase phase){
    Event e;e.actionRevision=action;e.eventSequence=sequence;e.incarnation=11;e.descriptorKey=0x1234;e.kindMask=5;
    e.path.count=2;e.path.ids[0]=0x4AF05BFE;e.path.ids[1]=0x7560F209;e.victim=npc_paired::Victim::ClientPlayer;e.phase=phase;
    if(phase==Phase::Ended)e.end=npc_paired::End::Dead;
    return e;
}

void NoteKeepsTheLatestOpenStateOfTheCurrentAction(){
    j::Journal journal;Event open;
    j::Note(journal,State(3,1,Phase::Begin));
    assert(!j::OpenFor(journal,State(3,1,Phase::Begin),open)&&!open.actionRevision); // not an End
    j::Note(journal,State(3,2,Phase::Active));
    j::Note(journal,State(3,3,Phase::Ended));
    // The End keeps its own action's open state, the latest one (Active).
    assert(j::OpenFor(journal,State(3,3,Phase::Ended),open)&&open.phase==Phase::Active&&open.eventSequence==2);
    // Another action's End never gets it.
    assert(!j::OpenFor(journal,State(4,4,Phase::Ended),open)&&!open.actionRevision);
    // Nor does an End no newer than the open state (sequence order on the wire).
    assert(!j::OpenFor(journal,State(3,2,Phase::Ended),open));
    // A different descriptor or victim is a different action.
    auto other=State(3,5,Phase::Ended);other.descriptorKey=0x9999;assert(!j::OpenFor(journal,other,open));
    // An End of a new action drops the old open state.
    j::Note(journal,State(5,6,Phase::Ended));
    assert(!journal.open.actionRevision&&!j::OpenFor(journal,State(3,7,Phase::Ended),open));
    // A cleared row (no action) clears the journal.
    j::Note(journal,State(6,8,Phase::Begin));j::Note(journal,Event{});assert(!journal.open.actionRevision);
}

void DecideSendsTheBeginBeforeAnEndTheFriendNeverGot(){
    const auto begin=State(9,4,Phase::Begin),end=State(9,5,Phase::Ended);
    // The capture saw only the End: open state first, then the End.
    j::Delivery d;auto plan=j::Decide(d,end,&begin,true);
    assert(plan.sendOpen&&plan.sendLatest&&!plan.suppressed);
    j::Sent(d,begin);j::Sent(d,end);assert(d.openSent&&!d.endOnlySent);
    // Re-sends until applied carry only the End.
    plan=j::Decide(d,end,&begin,true);assert(!plan.sendOpen&&plan.sendLatest&&!plan.suppressed);
    // An ordinary grab: the Begin went out by itself, the End follows alone.
    j::Delivery ordinary;plan=j::Decide(ordinary,begin,nullptr,true);assert(!plan.sendOpen&&plan.sendLatest);
    j::Sent(ordinary,begin);plan=j::Decide(ordinary,end,&begin,true);assert(!plan.sendOpen&&plan.sendLatest);
    // A journaled state of another action, or one not older than the End, is never sent with it.
    j::Delivery mismatch;const auto stale=State(8,3,Phase::Begin);
    plan=j::Decide(mismatch,end,&stale,true);assert(!plan.sendOpen&&plan.sendLatest);
    const auto later=State(9,6,Phase::Active);
    plan=j::Decide(mismatch,end,&later,true);assert(!plan.sendOpen&&plan.sendLatest);
}

void DecideSuppressesARefusedEndOnlyState(){
    const auto end=State(9,5,Phase::Ended);
    j::Delivery d;auto plan=j::Decide(d,end,nullptr,true);
    assert(!plan.sendOpen&&plan.sendLatest&&!plan.suppressed);   // once: its refusal stays visible
    j::Sent(d,end);assert(d.endOnlySent&&!d.openSent);
    for(int i=0;i<8;++i){plan=j::Decide(d,end,nullptr,true);assert(!plan.sendOpen&&!plan.sendLatest&&plan.suppressed);}
    // [npc] paired_begin_journal = 0: the old latest-state sends, every time.
    j::Delivery off;const auto begin=State(9,4,Phase::Begin);
    for(int i=0;i<3;++i){plan=j::Decide(off,end,&begin,false);assert(!plan.sendOpen&&plan.sendLatest&&!plan.suppressed);j::Sent(off,end);}
}
}

// One native grab is one encounter (thirty of them in 4 s).
static void OneGrabOneEncounter(){
    npc_paired::GivenUp g;constexpr uintptr_t Joe=0x1000,Other=0x2000,Action=0x9000;
    assert(!g.Holds(Joe,1,Action,5));
    g.Note(Joe,1,Action,5);g.Note(Other,1,Action+0x100,1);
    for(int poll=0;poll<100;++poll)assert(g.Holds(Joe,1,Action,5));          // as long as that action runs
    assert(!g.Holds(Joe,1,Action,6));                                        // the next grab, built in the same place
    assert(!g.Holds(Joe,1,Action,5));                                        // and the old one is forgotten
    assert(g.Holds(Other,1,Action+0x100,1));
    assert(!g.Holds(Other,1,0,0)&&!g.Holds(Other,1,Action+0x100,1));         // no grab any more
    g.Note(Joe,1,Action,5);assert(!g.Holds(Joe,2,Action,5));                 // another level
    g.Note(0,1,Action,5);g.Note(Joe,1,0,5);assert(!g.Holds(Joe,1,0,5)&&!g.Holds(0,1,Action,5));
    for(uintptr_t i=1;i<=npc_paired::GivenUp::Rows;++i)g.Note(i*0x10,1,Action+i,1);
    for(uintptr_t i=1;i<=npc_paired::GivenUp::Rows;++i)assert(g.Holds(i*0x10,1,Action+i,1));

    npc_paired::Refused r;
    assert(!r.Holds(Joe,1,77,3));r.Note(Joe,1,77,3);
    assert(r.Holds(Joe,1,77,3)&&r.Holds(Joe,1,77,2));                        // resends that were under way
    assert(!r.Holds(Joe,1,77,4)&&!r.Holds(Joe,1,78,3)&&!r.Holds(Joe,2,77,3)&&!r.Holds(Other,1,77,3));
    r.Note(Joe,1,77,9);assert(r.Holds(Joe,1,77,9)&&!r.Holds(Joe,1,77,10));
    r.Note(Joe,1,77,0);assert(r.Holds(Joe,1,77,9));

    // EAE3F8, a Joe's stagger, holds no reserved pair; the struck player (EADF28) does.
    assert(npc_paired::UsesReservation(0xEAE1B8)&&npc_paired::UsesReservation(0xEADF28)&&npc_paired::UsesReservation(0xEAE4B8));
    assert(!npc_paired::UsesReservation(0xEAE3F8)&&!npc_paired::UsesReservation(0));
}
static void Leftovers(){
    using npc_paired::Leftover;Leftover l;const uint32_t ms=Leftover::kAttackerMs;
    assert(!l.Due(0,0,1000,ms));assert(!l.Due(0x100,3,1000,ms));assert(!l.Due(0x100,3,1000+ms-1,ms));assert(l.Due(0x100,3,1000+ms,ms));
    const uint32_t again=Leftover::kAgainMs,t=1000+ms;
    assert(!l.Due(0x100,3,t+1,ms)&&l.Due(0x100,3,t+again,ms)&&l.Due(0x100,3,t+2*again,ms)&&l.Due(0x100,3,t+3*again,ms)&&!l.Due(0x100,3,t+9*again,ms));   // told four times, no more
    assert(!l.Due(0x100,4,1000+5*ms,ms)&&l.Due(0x100,4,1000+6*ms,ms));                                                          // the same memory, another grab
    assert(!l.Due(0,0,1000+6*ms,ms)&&!l.Due(0x100,4,1001+6*ms,ms));                                                             // it ended by itself in between
}
int main(){
    Leftovers();
    OneGrabOneEncounter();
    _CrtSetReportMode(_CRT_ASSERT,_CRTDBG_MODE_FILE);_CrtSetReportFile(_CRT_ASSERT,_CRTDBG_FILE_STDERR);
    _set_abort_behavior(0,_WRITE_ABORT_MSG|_CALL_REPORTFAULT);
    NoteKeepsTheLatestOpenStateOfTheCurrentAction();
    DecideSendsTheBeginBeforeAnEndTheFriendNeverGot();
    DecideSuppressesARefusedEndOnlyState();
    // The end of a grab that nothing replaces on a replica (npc_paired_leftover.h Spent), and a host that falls silent about one.
    for(const uint32_t start:{1000u,0u,0xFFFFFFF0u}){
        using namespace aimp::npc_paired;
        Spent s;assert(!s.Due(7,1,0x37,2,true,start)&&!s.Due(7,1,0x37,2,true,start+Spent::kMs-1)&&s.Due(7,1,0x37,2,true,start+Spent::kMs)); // over, walking, standing still
        assert(!s.Due(7,2,0x37,2,false,start+90)&&!s.Due(7,2,0x37,2,false,start+100)&&s.Due(7,2,0x37,1,false,start+130));     // the next one at the same address has its own time
        assert(!s.Due(7,2,0x21,2,false,start+200)&&!s.action);                                                    // it still runs: its own end comes first
        assert(!s.Due(7,2,0x37,5,true,start+300)&&!s.Due(7,2,0x37,5,true,start+900));                       // mode 5 and a request for it: a grab is meant
        assert(!s.Due(7,2,0x37,5,false,start+901)&&s.Due(7,2,0x37,5,false,start+940));                      // mode 5 without one: it waits for this action itself
        assert(!s.Due(0,0,0x37,2,false,start+941)&&!s.action);
        const uint32_t heard=start?start:1;
        assert(!Silent(0,start+90000,0,0)&&!Silent(heard,heard,0,0)&&!Silent(heard,heard-5,0,0));           // never spoken, now, a clock read earlier
        assert(!Silent(heard,heard+kSilentMs+240,210,30)&&Silent(heard,heard+kSilentMs+241,210,30));        // the link and slow frames add to it
    }
    // The copy and the Joe's recovery, with the times: the grab ended at .000, the friend made samples of its own again 2.2 s later, the
    // Joe was through with its half after 4.28 s. The copy took its input only then.
    {
        using namespace aimp::npc_paired;using Do=Freed::Do;
        assert(Freed::Judge(true,false,true,9000)==Do::Nothing);                  // the grab itself runs: whatever the samples say, that is copy_held.h's matter
        assert(Freed::Judge(false,true,false,9000)==Do::Nothing);                 // let go before
        uint32_t freeAt=0;for(uint32_t t=0;t<=4278&&!freeAt;t+=16){const uint32_t plays=t>=2216?t-2216:0;if(Freed::Judge(true,true,true,plays)==Do::EndItsHalf)freeAt=t;}
        assert(freeAt&&freeAt<=2216+300);
        for(uint32_t t=0;t<2216+Freed::kOwnerMs;t+=16)assert(Freed::Judge(true,true,true,t>=2216?t-2216:0)==Do::Nothing);   // both still play the break-out
        assert(Freed::Judge(true,true,false,0)==Do::LetGo);                       // the copy is through with its half by itself: at once
    }
    // Everything is left while the Alien holds a player that is down: cut after 0.6 s, idle in its place, in under a second; a death keeps its own time.
    {
        using namespace aimp::npc_paired;using Do=Leaves::Do;
        assert(Leaves::Judge(false,true,60000,false,0,0,true,true)==Do::Nothing&&Leaves::Judge(true,false,60000,true,60000,60000,true,true)==Do::Nothing);
        bool cut=false;uint32_t cutAt=0,idleAt=0;
        for(uint32_t t=0;t<5000&&!idleAt;t+=16){const auto what=Leaves::Judge(true,true,t,cut,cut?t-cutAt:0,cut?t-cutAt:0,true,cut);if(what==Do::Cut){assert(!cut);cut=true;cutAt=t;}else if(what==Do::Idle)idleAt=t;}
        assert(cutAt>=Leaves::kCutMs&&cutAt<700&&idleAt>=cutAt+Leaves::kIdleMs&&idleAt<1000);
        assert(Leaves::Judge(true,true,1500,true,900,900,false,false)==Do::Nothing&&Leaves::Judge(true,true,1500,true,900,900,true,false)==Do::Nothing);   // only its victim is left, or not over yet
        // Neither the cut nor idle is taken: forced in under three seconds, again and again until the pair is gone; long before the drain's limit for a grab.
        unsigned forced=0;uint32_t first=0,last=0;cut=false;for(uint32_t t=0;t<12000;t+=16){const auto what=Leaves::Judge(true,true,t,cut,cut?t-cutAt:0,cut?t-last:0,t<9000,false);
            if(what==Do::Cut){cut=true;cutAt=last=t;}else if(what==Do::Force){last=t;if(!forced++)first=t;}}
        assert(first>=Leaves::kCutMs+Leaves::kForceMs&&first<3000&&forced>40);
    }
    std::puts("npc_paired_journal: begin journal kept per action, Begin before an unseen End, End-only re-sends suppressed PASS");
}
