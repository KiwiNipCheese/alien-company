#pragma once
#include <cstdint>
// Which CATHODE trigger queue is current when EntityManager::process_triggers
// (RVA 52CE20) returns. Retail AI.exe SHA256 dde66521..., RVAs.
//
// EntityManager ([134EF40]):
//   +0 current queue handle. Scheduling inserts there: the entity trigger
//       method 5425A0 (the restore's GIVE_TO_PLAYER, 39C150) via 526BD0, and
//       530640/530490.
//   +4 pause-menu queue.
//   +8 saved-queue stack (object: +8 count, +C entries).
// Immediate trigger 530820: push the current queue (544EE0), install a fresh
//   queue (52D190, 52D0B0), schedule, process_triggers(4), then restore the
//   saved queue (52D0B0) and pop (52EF90). Restoring drops the temporary
//   queue's last reference (52B700): whatever is still in it is destroyed,
//   never processed.
// Pause menu 52FD30: push, switch to +4 (52D310), process_triggers(5), pop
//   (52F0E0).
// The frame's own pass (532040, mode [manager+BC], 5 in play) runs with an
// empty saved-queue stack. Mode numbers alone do not separate these passes.
// Immediate triggers are common: 256 from 366970 (call 366AA7) during
// the level load, then another 256 within ~1090 frames of play, e.g. from a
// scripted character filter 357540 (call 3575CA: fires 530820 at its entity
// with a character's pair and reads the verdict back).
//
// Native work deferred to the after-original of 52CE20 (equipment restore,
// held items, doors, pickups, tools, hiding, NPC/Alien lifecycle) schedules
// triggers into the current queue. Inside an immediate trigger that queue is
// the temporary one, so the work is silently lost: a remote copy's private
// weapon graphs got no GIVE.
namespace aimp::trigger_phase {

enum class Phase : uint8_t {
    Inactive,   // modes 1 and 2: 52CE20 processes nothing
    Frame,      // empty saved-queue stack: the frame queue is current
    Immediate,  // a temporary queue that 530820 destroys on return
    Pause,      // the pause-menu queue (52FD30); behaviour unchanged
    Unreadable, // manager layout could not be read; behaviour unchanged
};

struct Queues {uint32_t current=0,pause=0,saved=0;bool readable=false;};

// Read under the CATHODE section (134EF48), like every caller of 530820.
template<class Read> Queues ReadQueues(uintptr_t manager,Read read){
    Queues q;uint32_t stack=0;
    if(!manager||!read(manager,&q.current)||!read(manager+4,&q.pause)||!read(manager+8,&stack))return q;
    // The stack object is created with the level (52F150); none means none saved.
    if(stack&&(!read(stack+8,&q.saved)||q.saved>64))return q;
    if(!stack)q.saved=0;
    q.readable=true;return q;
}

inline Phase Classify(unsigned mode,const Queues& q){
    if(mode==1||mode==2)return Phase::Inactive;
    if(!q.readable)return Phase::Unreadable;
    if(!q.saved)return Phase::Frame;
    return q.current&&q.current==q.pause?Phase::Pause:Phase::Immediate;
}

// Deferred native phases run in every pass except an immediate trigger's.
// Skipping is not dropping: the work stays queued on our side and runs in the
// frame pass, which follows in the same or the next frame.
inline bool RunsDeferredWork(Phase phase){return phase!=Phase::Immediate;}

inline const char* Name(Phase phase){
    switch(phase){
    case Phase::Inactive:return "inactive";
    case Phase::Frame:return "frame";
    case Phase::Immediate:return "immediate";
    case Phase::Pause:return "pause";
    default:return "unreadable";
    }
}

} // namespace aimp::trigger_phase
