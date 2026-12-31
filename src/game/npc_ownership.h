#pragma once
#include <cstdint>
#include <string>

namespace aimp {

// ---------------------------------------------------------------------------
// Passive NPC replicas: the engine's own per-character authority switch.
//
// On a multiplayer client every NPC of a generic kind (npc_kind.h: Joes,
// humans; not players, not the Alien) is a replica of the host's. This module
// holds its "locally owned" byte spec+1F at 0 from the body's first AI phase
// (before 3342A0 can schedule its behaviour tree), so the replica never makes a
// decision and refuses every local damage/kill entry natively, while movement,
// the activity layer and the pose drive keep running from host data. On by
// default; [net] npc_passive_replicas = 0 is the debug switch that leaves the
// byte alone (the client's own behaviour tree then runs, as before).
// Decisions: npc_ownership_policy.h.
//
//
// Writes exactly one byte per held body, its spec+1F, only from that body's own
// AI phase; restores 1 in the same body's phase once this process is no longer
// a client. On the host it writes only the timed Alien's spawn hold
// (NpcOwnershipSetHostHold), the same way. Optionally (twin only, [twin]
// npc_ownership_census_s) runs one debug-register census of who reads a held
// replica's byte (read_watch.h, DR1).
// ---------------------------------------------------------------------------

// From the AI component update hook (full_player_ownership.cpp, 3342A0 entry)
// for every body except the full-player clone, before the original runs.
// `component` is the AI component (body+33E0), `body` its component+128.
void NpcOwnershipAiPhase(uintptr_t component, uintptr_t body);
// Render thread (FullPlayerOwnershipPoll): census arm/stop, periodic log line.
void NpcOwnershipPoll();
// status.json ownership.npc
std::string NpcOwnershipJson();

// [net] npc_passive_replicas (default on).
bool NpcOwnershipPassiveEnabled();
// Host only, the timed [spawn] alien gate (npc_position_channel.cpp PositionHostAlienSpawn): while a
// script pair is set, the host's own body of that pair is held exactly like a client replica, spec+1F = 0
// from its first AI phase: its behaviour tree never runs (no hunt, no grab, no kill) and local damage is
// refused, while its activity layer, movement and the NPC stream go on. 0,0 releases: the byte is restored
// in that body's own AI phase. The one write the host makes, and only for this pair.
void NpcOwnershipSetHostHold(uint32_t leaf, uint32_t parent);
// The NPC channel reports each tick whether this process is bound as the client
// of a remote NPC authority. Together with an armed client load lease
// (NpcReplicaBootstrapClient) this decides who is a replica.
void NpcOwnershipSetChannelClient(bool client);

// True while this module holds the body's byte at 0. A held replica never runs
// its own behaviour tree: the BT decision gates are retired for it, and its
// paired begin waives the selector eligibility only its own BT would compute.
bool NpcOwnershipHeld(uintptr_t body);
// Counts every NPC's AI phase: it stands still while the engine's world does.
uint32_t NpcOwnershipAiPhases();
// Evidence for one body: held, live spec+1F, and how often the real
// behaviour-tree executor 32B880 ran for it while held (must stay 0).
struct NpcOwnershipBody { bool held = false; int flag = -1; uint32_t heldExecutorRuns = 0, heldMs = 0; };
NpcOwnershipBody NpcOwnershipBodyRead(uintptr_t body);

// From the existing behaviour-tree executor detour (npc_live.cpp, 32B880 entry).
// Lock-free; counts real executor runs of held bodies.
void NpcOwnershipExecutorVisit(uintptr_t executor);

} // namespace aimp
