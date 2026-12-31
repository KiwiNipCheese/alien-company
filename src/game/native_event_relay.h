#pragma once
#include "net/native_event_wire.h"
#include <cstdint>
#include <string>

namespace aimp {

// ---------------------------------------------------------------------------
// Native event relay, game side.
//
// Production code. Attaches the engine's own apply transport (apply owner
// [17E1BD4]+0) while a
// multiplayer session is admitted, and keeps the engine the host: the
// transport answers IsHost = 1 everywhere, so local apply, spec+1F at creation,
// RequestCreate and every other branch stay on the no-transport path. It adds
// only what a host transport receives anyway: once per frame vt[+4] from the
// apply update (62A5D0) and, when the frame relayed anything, vt[+8](buffer).
//
//   host    vt[+8]: parse the frame's relayed apply buffer; keep the relayed F2
//           ids (net/native_event_policy.h) whose target is a character the
//           client has (an authored NPC by its shared pair, or the host player
//           whose client counterpart is the copy) and tag player pairs by role.
//   client  The copy of the host fires natively here too (replicated input);
//           its hit requests are dropped before the engine dispatches them
//           (request transport, NativeEventRelayRequestBuffer), because the
//           host's relayed event is the authoritative one. Relayed events whose
//           attacker is the client's own player are skipped: the client engine
//           presented its own attack when it happened.
//           vt[+4] at 62A5D0 (the frame point where a native client applies a
//           received buffer, 62A520): map roles to this machine's pairs, find
//           the proxy registered under the target pair, require a passive
//           character (spec+1F = 0) whose body matches, then run the
//           descriptor's own receive with owner+2C set, as 62A520 does. While
//           that receive runs, IsHost answers 0 on that thread only, so the
//           engine's echo suppression (62A4C0) drops any request the apply
//           triggers instead of processing it locally (no loop to the host).
//           A damage-over-time block the apply armed is undone; HP and death
//           stay on the host outcome lane (game/native_health_sync.cpp).
//
// When the twin capture experiment (game/native_net_capture.h) already owns
// the apply transport, its transport forwards here instead.
// ---------------------------------------------------------------------------

enum class NativeEventRole : uint8_t { None, Host, Client };

// Session thread, every tick. None stops capture and application and drops
// both queues (cumulative counters stay). Host/Client also resolve this
// machine's player pairs and attach the transport to the current owner.
void NativeEventRelayConfigure(NativeEventRole role);

// Host session thread: captured events, oldest first, with their capture tick.
struct NativeEventCaptured { native_event_wire::Event event; uint32_t capturedAt = 0; };
unsigned NativeEventRelayTake(NativeEventCaptured* out, unsigned capacity);

// Client session thread: one received event for native application at the
// next frame point. False when the queue is full or the role is not Client.
bool NativeEventRelaySubmit(const native_event_wire::Event& event, uint32_t sequence, uint32_t receivedAt);

// This machine relays as the host of an admitted session.
bool NativeEventRelayHosts();
// Client session thread: damage its own scripts did to its own player since the last call (native_event_policy.h ScriptHit).
unsigned NativeEventRelayTakeScriptHits(native_event_wire::Event* out, unsigned capacity);
// Host session thread: one of them, for the copy, at the next frame point.
bool NativeEventRelaySubmitScriptHit(const native_event_wire::Event& event, uint32_t receivedAt);
// Client session thread: NPCs its own blasts struck on its screen (native_event_policy.h BlastHit); host session thread: one of them, struck here too.
unsigned NativeEventRelayTakeBlastHits(native_event_wire::Event* out, unsigned capacity);
bool NativeEventRelaySubmitBlastHit(const native_event_wire::Event& event, uint32_t receivedAt);
// Host, inside a blast of the friend's copy: may it strike this NPC, or did the friend's word do that already?
bool NativeEventRelayCopyBlastStrikes(uint32_t leaf, uint32_t parent, uint32_t ammo);

// Client session thread: NPCs its own shots struck on its screen (native_event_policy.h FriendHit). Host session thread: the friend tells its hits, so those of
// its copy are dropped from now on; one of them, for the next frame point.
bool NativeEventRelayTellsFriendHits();      // [net] friend_hits
bool NativeEventRelayTellsFriendBlows();     // and friend_blows
unsigned NativeEventRelayTakeFriendHits(native_event_wire::Event* out, unsigned capacity);
void NativeEventRelayFriendTells(bool blows);
bool NativeEventRelaySubmitFriendHit(const native_event_wire::Event& event, uint32_t receivedAt);
// Host: the friend tells its blows, so its copy asks no Joe whether it catches a swing (npc_paired_native.cpp Counters); the friend's word does.
bool NativeEventRelayFriendBlows();
// Host, the friend's copy begins a swing (27B720): at `target`, found by itself, or at the one the friend told. 0: at nobody, a swing in the air.
uintptr_t NativeEventRelayCopySwing(uintptr_t copy, uintptr_t target);
void NativeEventRelayTwinBlowsMiss(bool on);      // twin only: every swing of the copy goes into the air

struct NativeEventRelayTotals { uint32_t applied = 0, skipped = 0; };
NativeEventRelayTotals NativeEventRelayTotalsRead();

// status.json "nativeEvents.relay".
std::string NativeEventRelayJson();

// --- called by an apply transport (ours, or the twin capture's) -------------
// True only on the thread running a relayed apply: IsHost must answer 0.
// `caller` is the engine's return address of that IsHost call.
bool NativeEventRelayAnswersClient(uintptr_t caller);
// The apply update's per-frame IsHost call (return address 62A5D0).
void NativeEventRelayFrame();
// vt[+8]: the frame's apply buffer (a native {alloc, data, size, cap} vector).
void NativeEventRelayApplyBuffer(const void* buffer);
// Request transport vt[+4](&buffer) on a client, before 62A3F0 dispatches the
// frame's requests locally: drops the hit requests (A21..A24) whose source is
// the client's copy of the host, rewriting the buffer and its size in place.
// The host is authoritative for the host player's attacks and relays its hit.
// On a host whose friend tells its own hits: drops those of its copy on NPCs (CopyHitYields).
void NativeEventRelayRequestBuffer(void* buffer);

} // namespace aimp
