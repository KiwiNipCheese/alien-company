#pragma once
#include "game/full_player_identity_policy.h"
#include <cstdint>
#include <string>

// The remote player's copy as a real CATHODE Character.
//
// The copy is built from the captured THE_PLAYER create request, with no
// authored Character entity of its own, so its script pair resolved nothing:
// 5236A0 returned no entity, and an authored command (Hiding_logic, the hiding
// kill) could not bind it as its actor. This module instantiates a private
// TemporaryEntity of Archetypes\Cutscene_Actors\Ripley_3P_v4 (8585AE74; six
// nodes) through the engine's factory 530950 + spawn 524B60, exactly as the
// private hiding graphs are made. Its Character PlayerCharacter1_1 (5EA80A72,
// character_type THE_PLAYER, left in bodyless constructor state 6, never
// spawned) becomes the copy's identity:
//   * Begin waits for it (one native frame pass); the copy's create request then
//     carries its script pair (4C3360: 5EA80A72 / its instance hash), so the
//     engine registers the body under that pair.
//   * Once the body exists the identity is bound with the two stores the
//     engine's own spawn completion makes (D5E00: +E4 body, +E8 body id, read
//     back by 91DE0), and verified: 5236A0(body+54) is this entity, 4B4810
//     (LOGIC_CHARACTER) and 4B4760 (CHARACTER) return the copy's body.
// The local player resolves the same way through its authored
// SpawnPositionSelect/PlayerCharacter_1 (B222F72F).
namespace aimp {
struct FullPlayerIdentitySnapshot {
    full_player_identity::State state=full_player_identity::State::Idle;
    const char* reason="idle";
    bool installed=false,resolves=false,logical=false,character=false;
    uint32_t generation=0,pair[2]{},entityState=0,bodyId=0,created=0,bound=0,unbound=0,retired=0;
    uintptr_t temporary=0,entity=0,allocation=0,body=0;
};
void FullPlayerIdentityInstall(uintptr_t base);
// The copy's spawn gate (FullPlayerRemoteBegin; any thread): true once the
// identity is ready or definitively unavailable.
bool FullPlayerIdentityRequest(uint32_t generation);
// The script pair a copy's create request carries (only while Ready).
bool FullPlayerIdentityPair(uint32_t generation,uint32_t pair[2]);
// Native frame pass, CATHODE section held (PlayerHidingNativePhase).
void FullPlayerIdentityPhase(uintptr_t base,void* manager,unsigned mode);
// Teardown request (PlayerHidingNativeClear). A bound identity stays with its
// living body; it is released once that body is gone.
void FullPlayerIdentityClear();
void FullPlayerIdentityForget(bool newWorld);   // game/partner_leftovers.h: one that failed, or belongs to a world that is gone, starts again
bool FullPlayerIdentityBound(uintptr_t body);
FullPlayerIdentitySnapshot FullPlayerIdentityRead();
std::string FullPlayerIdentityJson();
}
