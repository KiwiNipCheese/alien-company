#pragma once
#include <cstdint>
#include <string>

namespace aimp {

// ---------------------------------------------------------------------------
// Native event relay channel. Host -> client:
// the retail F2 events the host engine applied (hits, kills, logic messages),
// captured by game/native_event_relay.cpp, sent reliable and ordered, applied
// on the client through each message's own native receive on passive
// characters only. Client -> host: a receipt (diagnostic only).
//
// Bound to the admitted load and both player epochs like the other gameplay
// channels; opens when gameplay is admitted and closes with it. Presentation
// only: it never ends a session. Events older than
// session_timeouts::kOrderedEventMaxAgeMs (capture -> application, as far as
// either side can measure) are dropped instead of played late.
// ---------------------------------------------------------------------------
struct NativeEventChannelSnapshot {
    bool prepared = false, host = false;
    uint32_t taken = 0, sent = 0, packets = 0, stale = 0, sendFailures = 0;
    uint32_t received = 0, rejected = 0, duplicates = 0, gaps = 0, submitted = 0, refused = 0;
    uint32_t acksSent = 0, acksReceived = 0, nextSequence = 1, highest = 0;
    uint32_t peerAcked = 0, peerApplied = 0, peerSkipped = 0;
    const char* state = "idle";
};
void NativeEventChannelTick(uint64_t host, const uint64_t* admitted, unsigned count, bool gameplayReady);
bool NativeEventChannelReceive(uint64_t sender, const uint8_t* data, unsigned size);
void NativeEventChannelReset();
NativeEventChannelSnapshot NativeEventChannelRead();
// status.json "nativeEvents": {"channel":{...},"relay":{...}}
std::string NativeEventChannelJson();

} // namespace aimp
