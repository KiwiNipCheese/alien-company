#pragma once
#include <cstdint>
#include <string>

namespace aimp {

// ---------------------------------------------------------------------------
// The engine's own ownership switch for the full-player clone.
//
// Every character carries a per-character spec at Character+64 (the manager
// record's +30). spec+1C says "player character", spec+1F says "locally owned":
// computed at 3D3BB2..3D3C06 from request+48 (user id) for players and IsHost
// for NPCs. 182 retail sites branch on +1F; 137 of them together with +1C are
// the local-player-only paths (camera, HUD, game-over, death report, inventory
// UI), and the damage entry points (3CC900, 3D0C10, 3D0C70) refuse to apply
// damage to a body that is not locally owned. The clone copies the local user
// id, so the engine marks it locally owned and runs all of that for it.
//
// Modes (aimp.ini [ownership] mode, or the ownership-* mailbox commands):
//   local   leave the byte as the engine computed it (previous behaviour)
//   window  hold +1F at 0, raise it to 1 only while the clone's own simulation
//           runs: the action-service update 282830 (input), the AI component
//           update 3342A0 (it schedules the behaviour-tree executor, which
//           drives 282830, only for a local player), the per-character
//           update 3D4450 (weapon controller, local-only block and its tail
//           call into the action manager 272940), the action controller
//           update 3E3A30 (every action update, then 272940 again for action
//           start and destruction, so the victim-side grab flow still runs
//           exactly as before behind the paired gates and no action changes
//           phase during its lifetime), and,
//           when own_damage is set, the generic damage entries 3CC900/3D0C70
//           with the clone as victim. 3D0C10 stays closed: for a not-local
//           victim the engine calls it unconditionally at grab entry and relies
//           on the flag to make it a no-op. The one exception:
//           the Alien grab's own three kill calls (27631B/255B7C/25B316
//           returns) from a locally simulated attacker, so the host's Alien
//           kills the copy as it kills a local player (killWindows). And
//           (alienWindows) the actor/AI/action updates of a locally simulated
//           Alien whose own target is the clone, or whose grab holds it: its
//           attack checks branch on the target's +1C/+1F like for the local
//           player, and the victim action it places on the clone is built with
//           the local sub-objects the clone's own windows later destroy.
//   remote  hold +1F at 0 always (measurement: what the engine does natively)
//
// The yaw gates replace the body-yaw slaving in 24F400 (and the paired
// variants 25A8C0/25FA10): for the exact clone the local camera yaw is replaced
// by the admitted input heading, or held when no frame is presenting.
// ---------------------------------------------------------------------------

enum class OwnershipMode { Local, Window, Remote };

struct OwnershipSnapshot {
    OwnershipMode mode = OwnershipMode::Local;
    bool attached = false, yawGates = false, damageGates = false, updateGate = false, aiGate = false, actionGate = false;
    bool weaponInputGates = false, killGate = false;
    uintptr_t body = 0, spec = 0;
    int flagNow = -1;            // live byte, -1 when unreadable
    long windowDepth = 0;
    unsigned inputWindows = 0, updateWindows = 0, actionWindows = 0, aiWindows = 0, damageWindows = 0, flagWrites = 0;
    unsigned killWindows = 0, alienWindows = 0;
    // B25/B26 receivers (3CE020/3CDCF0) on the clone: hits seen, windows opened
    // for a shooter simulated here, refused (player/replica shooter, switch off).
    bool gunfireGates = false;
    unsigned gunfireSeen = 0, gunfireWindows = 0, gunfireRefused = 0;
    uint32_t gunfireShooter = 0;
    unsigned yawVisits = 0, yawSubstituted = 0, yawHeld = 0;
    unsigned weaponInputVisits = 0, weaponInputSubstituted = 0, weaponInputNeutral = 0;
    bool headingPresenting = false; float heading = 0;
    bool censusActive = false;
};

// Installs the 3D4450 / 3E3A30 / 3342A0 / 3CC900 / 3D0C70 / 3D0C10 hooks and the three yaw gates. Every
// hook passes through for bodies other than the attached clone.
void FullPlayerOwnershipInstall();
// After the native factory returns for the exact clone: record its spec and
// apply the configured mode.
void FullPlayerOwnershipAttach(uintptr_t body);
// Frozen pre-destroy body/generation only; this never touches the old spec.
void FullPlayerOwnershipRetirementComplete(uintptr_t body,uint32_t generation);
// From the action-service update hook, around the original 282830 call.
void FullPlayerOwnershipEnterInput(uintptr_t body);
void FullPlayerOwnershipLeaveInput(uintptr_t body);
// Around one native callback of the clone's own held-item graph (full_player_held.cpp): those run in trigger
// processing, outside the windows above, and check the owner's spec+1F. Leave only after a true Enter.
bool FullPlayerOwnershipEnterHeld(uintptr_t body);
void FullPlayerOwnershipLeaveHeld();
// Latest admitted heading for the clone, published by the input consumer.
void FullPlayerOwnershipPublishHeading(uintptr_t body, bool presenting, float heading);
// Mailbox: ownership-local | ownership-window | ownership-remote |
// ownership-census-on | ownership-census-off. Returns the result string.
const char* FullPlayerOwnershipCommand(const std::string& command);
// Render thread: config reload, generation change, census flush, 1 Hz readback.
void FullPlayerOwnershipPoll();
OwnershipSnapshot FullPlayerOwnershipRead();
std::string FullPlayerOwnershipJson();

// Read by the census handler: >0 while an ownership window is open.
extern volatile long g_ownershipWindowDepth;

} // namespace aimp
