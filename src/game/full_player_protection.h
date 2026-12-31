#pragma once
#include <cstdint>
#include <string>

// Scripted player protection on the other player's copy.
//
// A keyboard scene (TECH_COMMS Array_ControlRoom_Section_1/Use_Keyboard_1, the only
// Archetypes\Gameplay\Use_Keyboard and the only Archetypes\Script\Logic\PlayerSceneSettings
// instance in the level's commands) protects "the player" while it types: UI_Icon start ->
// PlayerSceneSettings.SetPlayer -> TriggerObjectsFilter_2 on VariableThePlayer ->
//   Interaction_1.start_interaction (1AC7D0, Interaction vtable E5E1F0 slot 0): players[0]
//     flag 30 PREVENT_GRAPPLES = !interruptible_on_start (body+425A, via 385B10), +427C/+4280
//     = the interaction's pair; stop_interaction 1AC8B0 clears both;
//   TriggerBindCharacter_1 -> LogicGate_1 (IsInteraction = True) -> CHR_SetInvincibility_1
//     damage_mode 2 INVINCIBLE (apply 0937B0, vtable DD18A8: mode 0 zeroes body+2E8/+2EA,
//     1 DAMAGED_BY_PLAYER_ONLY ors 8 into +2EA, 2 INVINCIBLE ors 8 into +2EA and +2E8);
//     EndScene restores damage_mode 0 (CHR_SetInvincibility_2).
// The health apply 3C44F0 (from 3CAAC0) takes no damage while body+2E8 != 0, and only a
// player's while body+2EA != 0. The grab/attack gates read flag 30 on the target (2F5600 at
// 2F567D, 2F3CA0 at 2F3DAE, 24EFB0, 25A0E0, 2600E0).
//
// UI_Icon start comes only from the local HUD (16BFE0), so the scene runs only on the
// using player's own machine and binds only its own body; the copy the host's NPCs and
// Alien actually attack is never protected. The PlayerSceneSettings WithdrawAlien output is
// not consumed anywhere in TECH_COMMS (no Alien withdrawal to mirror), and flag 31
// PREVENT_ALL_ATTACKS is set by no part of the scene (the hiding channel owns it on the copy).
//
// The bits are generic: the Interaction entity (879 in TECH_COMMS: keypads, Save_Terminal, Rewire,
// Door_Brace, vents, lifts) sets flag 30 on players[0] for every uninterruptible interaction, and
// CHR_SetInvincibility is any script's. The copy gets whatever its source player has, as retail
// gives that player.
// So the source's protection travels as a level in the PLR State (byte 126, these bits) and,
// in the CATHODE frame pass, this module mirrors it onto the copy: the same bits the native
// setters write, owned only where this module changed them, released when the partner's
// scene ends or its stream goes away. The scene stops the source's action service (no
// CaptureSource while it plays), so the source side's pass of this module also refreshes the
// State while the source is protected and stalled (FullPlayerSourceProtectedRefresh). A kill's own zeroing of +2E8/+2EA (26FF00, 275F10,
// 255B30, 27C8E0) is never fought.
namespace aimp {
namespace full_player_protection {

constexpr uint8_t kInvincible = 1;   // body+2E8 bit 3 (damage_mode 2)
constexpr uint8_t kPlayerOnly = 2;   // body+2EA bit 3 (damage_mode 1 and 2)
constexpr uint8_t kNoGrapple = 4;    // logic flag 30 PREVENT_GRAPPLES, body+425A
constexpr uint8_t kMask = 7;
constexpr uint8_t kDamageBit = 8;
constexpr uint32_t kDamageAll = 0x2E8, kDamagePlayer = 0x2EA, kFlags = 0x423C, kGrappleFlag = 30;

// The protection bits of a Character body. read(address, uint8_t&) -> bool.
template <class ReadByte> bool Capture(uintptr_t body, ReadByte read, uint8_t& out) {
    out = 0;
    uint8_t all = 0, player = 0, grapple = 0;
    if (!body || !read(body + kDamageAll, all) || !read(body + kDamagePlayer, player) || !read(body + kFlags + kGrappleFlag, grapple))
        return false;
    out = uint8_t((all & kDamageBit ? kInvincible : 0) | (player & kDamageBit ? kPlayerOnly : 0) | (grapple ? kNoGrapple : 0));
    return true;
}

// The mirror on one copy body: which bits this module set and still owns.
struct Mirror {
    uintptr_t body = 0;
    uint8_t owned = 0;
};
struct Plan {
    uint8_t set = 0, clear = 0;
};
// wanted: the partner's latest protection (active: an admitted stream binds the copy);
// current: the copy's bits now; alive: the copy has HP. Sets only bits the copy lacks
// (and then owns them), clears only owned bits it still has, never re-sets an owned bit
// something native cleared meanwhile (a kill).
inline Plan Step(Mirror& m, uintptr_t body, bool active, bool alive, uint8_t wanted, uint8_t current) {
    Plan p;
    if (body != m.body) { m.body = body; m.owned = 0; }
    if (!body) return p;
    const uint8_t target = active ? uint8_t(wanted & kMask) : 0;
    p.clear = uint8_t(m.owned & ~target & current);
    m.owned = uint8_t(m.owned & target);
    if (alive) {
        p.set = uint8_t(target & ~m.owned & ~current & kMask);
        m.owned = uint8_t(m.owned | p.set);
    }
    return p;
}

}  // namespace full_player_protection

// CATHODE frame pass only (door_trace.cpp ProcessTriggers, deferred phases).
void FullPlayerProtectionPhase(uintptr_t base, void* manager, unsigned mode);
std::string FullPlayerProtectionJson();
}  // namespace aimp
