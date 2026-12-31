#pragma once
#include <cstdint>

// How long a connected session waits before treating silence as failure.
//
// Most connected-path messages are acknowledged by the other game instance
// after its own engine applies them. Either instance can stall for several
// seconds (level streaming, a busy PC, two copies of the game on one machine),
// so a 5 s deadline ended whole sessions on a single hitch. These bounds keep
// the same failure semantics but only fire on a real loss. The design envelope
// is 10-15 fps with stalls of up to 30 s on either instance; freshness windows for once-per-frame
// samples stretch below 10 fps by measured frame time (net/frame_window.h).
namespace aimp::session_timeouts {

// Waiting on the PEER: a receipt, readback or result for something we sent.
constexpr uint32_t kPeerReceiptMs = 60000;       // longest expected stall (30 s) + RTT

// Waiting on OUR OWN engine to run a native phase/callback we queued.
constexpr uint32_t kNativeApplicationMs = 60000; // a local 30 s stall delays our own phases too

// No authenticated traffic from the peer at all. The stalled side sends
// nothing, so this must exceed the longest stall of either instance.
constexpr uint32_t kPeerSilenceMs = 60000;
// The same on the host when Steam itself says that the partner left (net/peer_latch.h): its game is gone, not stalled. A stall or a long load
// keeps a player in the lobby, because Steam and not the game answers for it. A crashed or closed game
// was out of the lobby 1 to 8 s after its last word, and no game was seen to go on after more than about 10 s of both; the partner's body
// used to stand there for the whole minute. [net] left_partner_s; 60 = as before.
constexpr uint32_t kPeerLeftMs = 20000;
constexpr uint32_t kPeerLeftSeenMs = 10000;   // for so long, in ticks that ran, the lobby must have been without the partner

// Age limit for ORDERED, acknowledged player events (action transitions,
// equipment, health, medical, hiding state, tool completion) from native
// capture to native application. One capture->peer-native->ACK round trip is
// 3-4.5 frames: 200-450 ms at 10-15 fps. Movement State keeps its own
// frame-derived send bound and lease (100/250 ms at 10+ fps,
// net/frame_window.h); this window never applies to continuous samples.
constexpr uint32_t kOrderedEventMaxAgeMs = 3000;

// Waiting for the native world to become ready for gameplay after a load.
constexpr uint32_t kBootstrapReadyMs = 45000;
// What a joining client's game is held in meanwhile (its NPCs passive, its own health the host's). The admission is bounded by the
// session (net/joinable_policy.h: 60 s for the bodies, 130 s in all); these holds must outlast it and never end an attempt themselves.
constexpr uint32_t kBootstrapHoldMs = 150000;

// A carried level transition (net/load_channel.cpp): both endpoints retire the copy, every channel
// and every native owner of the level they leave. That is native work on each side (a copy's
// retirement waits for its paired/NPC owners) behind a stall of either instance.
constexpr uint32_t kLevelTransitionDrainMs = kNativeApplicationMs;
// The native level switch itself: unload, load and the arrival script of a whole level (TECH_HUB is
// ~740 MB of level data). Longer than a checkpoint reload of the current level, which keeps the
// level's resident data; peer silence during it is judged against the same bound.
constexpr uint32_t kLevelTransitionLoadMs = 240000;

// The timed [spawn] alien: the host keeps its Alien passive until the client's replica of it has
// reported (npc_position_channel.cpp PositionHostAlienSpawn). A replica that has not reported after
// this long (a peer receipt, behind a stall of either instance) is reported; the Alien stays held,
// inert and unharmed, and the session goes on. It is never despawned or released without a replica.
constexpr uint32_t kAlienReplicaBindMs = kPeerReceiptMs;

} // namespace aimp::session_timeouts
