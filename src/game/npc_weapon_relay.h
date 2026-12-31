#pragma once
#include "net/npc_weapon_wire.h"
#include <cstdint>
#include <string>

namespace aimp {

// ---------------------------------------------------------------------------
// NPC weapon event relay, game side. An NPC fires only through its own weapon controller
// (3CCFB0, owner-only behind spec+1F), and the shot's presentation (muzzle
// flash, tracer, shells, smoke, fire sound, impacts, AI gunshot noise) is the
// CATHODE event 0x100014 its item posts to its own AIMED_WEAPON entity in
// 384850. That event is not a network message, so a passive replica never
// shows a remote shot.
//
//   host    384850 detour (after the original): a shot of a non-player
//           character this process simulates (spec+1F set, spec+1C clear) is
//           captured with its HITD records and the host tick. The drawn state
//           of every such armed NPC is polled in the frame pass.
//   client  in the 52CE20 frame pass (trigger_phase Frame/Pause): resolve the
//           shooter by script pair (passive replica, spec+1F clear), find its
//           weapon item on its own controller (body+1100: the slot item whose
//           +14/+18 pair matches, else its current slot's item), remap the
//           records (net/npc_weapon_wire.h Remap) and post the same event
//           through 530640 when the replica's presentation clock reaches the
//           shot. The engine's own AIMED_WEAPON handler 14A240 then fires
//           on_impact per record and on_fired_success. Drawn state differences
//           are applied with the ungated native draw 3D5C90 / holster 3C3980.
//   twin    census of on_fired_success (4C9BF0) and on_impact (4C9C80) calls
//           (thiscall entity, 3 args, RET 10) per replica weapon entity.
// ---------------------------------------------------------------------------
enum class NpcWeaponRole : uint8_t { None, Host, Client };

void NpcWeaponRelayInstall();
// Session thread, with the native event channel's role.
void NpcWeaponRelayConfigure(NpcWeaponRole role);
// 52CE20 after-original (door_trace.cpp ProcessTriggers), deferred phases only.
void NpcWeaponRelayTriggerPhase(uintptr_t base, void* manager, unsigned mode);

// Host session thread: captured shots and drawn states, oldest first.
struct NpcWeaponOut {
    npc_weapon::Kind kind = npc_weapon::Kind::Shot;
    npc_weapon::Shot shot;
    uint8_t states = 0;
    npc_weapon::State state[npc_weapon::MaxStates];
    uint32_t capturedAt = 0;
};
bool NpcWeaponRelayTake(NpcWeaponOut& out);
void NpcWeaponRelaySent(bool ok, npc_weapon::Kind kind);
// Client session thread.
bool NpcWeaponRelaySubmit(const npc_weapon::Packet& packet, uint32_t receivedAt);

// status.json "npcWeapons".
std::string NpcWeaponRelayJson();

} // namespace aimp
