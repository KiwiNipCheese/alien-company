#pragma once
// Host begin journal for generic NPC paired rows (the legacy Alien channel has
// its own immutable journal in npc_paired_native.cpp, Journal/JournalEnd).
//
// The generic NPC channel sends the latest paired state of a row until the peer
// applies it. A grab that begins and ends between two channel captures (100 ms
// at the paired send period, or one frame at very low fps) reached the client as
// the End of an encounter it never saw. The client refuses such an End
// (NpcPairedNativeSubmit: a new action needs a non-Ended phase), so the friend
// died through the health lane with no grab on screen, and the host re-sent the
// refused End about 8 times a second until the next encounter.
//
// The journal keeps the latest open (Begin/Active) state of the row's current
// action, as the native capture saw it. When a peer would get an End of an
// action it was never sent open, the host sends that open state first, then the
// End, on the same reliable ordered lane. Both are ordinary npc_paired v1 State
// packets with increasing sequences: the wire format is unchanged and an older
// client consumes them exactly as an in-time Begin followed by its End.
//
// Without an open state to send (journal off, or none captured), the End-only
// state goes out once per peer and action, and its re-sends are suppressed: the
// client refuses every End of an action it never got, so they change nothing.
//
// [npc] paired_begin_journal (default 1); 0 = the old behaviour exactly.
#include "net/npc_paired_wire.h"
namespace aimp::npc_paired_journal {
using npc_paired::Event;using npc_paired::Phase;

// Native side: what a generic row's capture saw of its current action.
struct Journal {Event open;};
inline void Note(Journal& j,const Event& source){
    if(!source.actionRevision){j={};return;}
    if(source.phase!=Phase::Ended)j.open=source;
    else if(!npc_paired::SameAction(j.open,source))j={};
}
// The journaled open state of `latest`'s action, when `latest` is its End.
inline bool OpenFor(const Journal& j,const Event& latest,Event& open){
    open={};
    if(latest.phase!=Phase::Ended||!j.open.actionRevision||j.open.phase==Phase::Ended||
       !npc_paired::SameAction(j.open,latest)||int32_t(latest.eventSequence-j.open.eventSequence)<=0)return false;
    open=j.open;return true;
}

// Channel side: one peer's delivery of the current action (reset with it).
struct Delivery {bool openSent=false,endOnlySent=false;};
struct Plan {bool sendOpen=false,sendLatest=false,suppressed=false;};
// `open` is the journaled open state of `latest`'s action (nullptr: none).
inline Plan Decide(const Delivery& d,const Event& latest,const Event* open,bool journal){
    Plan p;
    if(!journal||latest.phase!=Phase::Ended||d.openSent){p.sendLatest=true;return p;}
    if(open&&open->actionRevision&&open->phase!=Phase::Ended&&npc_paired::SameAction(*open,latest)&&
       int32_t(latest.eventSequence-open->eventSequence)>0){p.sendOpen=p.sendLatest=true;return p;}
    // End-only: the peer cannot accept it, but one copy keeps its refusal visible.
    if(d.endOnlySent)p.suppressed=true;else p.sendLatest=true;
    return p;
}
inline void Sent(Delivery& d,const Event& e){if(e.phase!=Phase::Ended)d.openSent=true;else if(!d.openSent)d.endOnlySent=true;}
}
