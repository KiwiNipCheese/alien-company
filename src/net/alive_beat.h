#pragma once
#include <cstdint>
namespace aimp {
// A friend's game that loads says nothing for as long as its main thread is busy: everything the mod sends goes out from the frame
// (the longest silence of a load was 0.8 s in play, but a slow PC can take many seconds). A game that has died says nothing
// either, and the host's world used to stand still for it for up to 60 s ([net] wait_for_friend). So a friend that is on its way in
// sends one tiny packet every half second from a thread of its own, whatever its main thread does, and the host does the same back:
// a friend's covered picture and halted world wait for a host that may be gone as well. Only those two waits look at it; no timeout of
// the session does.
void AliveBeatTo(uint64_t other);                // both, every session tick: whom to tell (0: nobody, the thread idles)
void AliveBeatHeard(uint64_t sender);            // any packet at all
bool AliveBeatHeardLately(uint64_t other);       // host: a friend that was heard in the last 30 s and is not in
void AliveBeatStop();                            // before the transport is closed
bool AliveBeatReceive(uint64_t sender,const uint8_t* data,unsigned size);
bool AliveBeatThere(uint64_t friendId);          // false: it did send, and has been silent for kBeatSilentMs since this side waits for it (joinable_policy.h)
}
