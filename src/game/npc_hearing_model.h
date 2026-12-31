#pragma once
#include <cstdint>

// Pure decisions of the NPC hearing census (npc_hearing.cpp), offline-tested
// by tools/test_npc_hearing_model.cpp. RVAs are retail AI.exe dde66521...
//
// The engine's hearing path:
// - Stimulus events live in the typed queue [world+18] (heads +4+type*4, next
//   +14, frame +10 against the queue's frame counter +20). The base event
//   (vtable DC7190, 0x34 bytes: type +C, position +18, time +24, source script
//   pair +28/+2C, strength +30) is published by 1772F0, the derived one
//   (vtable DC71B0, 0x3C bytes, flags +34..+39 copied from the source
//   character's +3E38..+3E3D, byte +3A) by 574D0; a few producers append
//   inline. 3A5310 ages them out after two frames.
// - Every NPC agent's listener (vtable EEDF34, slot 1 = 330C30) reads types 0
//   (movement noise -> HEARD_MOVEMENT through 32F080), 1 (combat noise ->
//   HEARD_COMBAT through 32F120), 2 (-> HEARD_MOVEMENT) and 6 (always the
//   local player). It resolves the source pair as a LOGIC_CHARACTER (2545C0),
//   requires a candidate relation (37A800) and a target record for the source
//   (2D57F0: agent+C list, record+42C body); the sense value lives at
//   record+18+sense*74+5C.
namespace aimp::npc_hearing {

enum Role : unsigned { RoleLocal = 0, RoleCopy = 1, RoleNpc = 2, RoleOther = 3, RoleCount = 4 };
constexpr unsigned TypeCount = 7;
constexpr unsigned KindCount = 4;      // observer kinds: Alien, Android, human, other
constexpr unsigned SenseCombat = 1, SenseMovement = 2;

inline const char* RoleName(unsigned role) {
    static const char* const names[RoleCount] = {"local", "copy", "npc", "other"};
    return role < RoleCount ? names[role] : "?";
}
inline const char* TypeName(unsigned type) {
    static const char* const names[TypeCount] = {"movement", "combat", "victim", "unused3", "impact", "suspicious", "reveal"};
    return type < TypeCount ? names[type] : "?";
}
// Profile kind (Character+64 -> +4) of the observing NPC.
inline unsigned KindIndex(uint32_t kind) { return kind == 1 ? 0u : kind == 2 ? 1u : (kind >= 3 && kind < 10) ? 2u : 3u; }
inline const char* KindName(unsigned index) {
    static const char* const names[KindCount] = {"alien", "android", "human", "other"};
    return index < KindCount ? names[index] : "?";
}

// Return addresses of the publisher calls (1772F0 base event, 574D0 derived event).
struct Producer { uint32_t rva; const char* name; };
inline constexpr Producer Producers[] = {
    {0x178180, "weapon_notifier_shot"},    // 178010: Weapon_AINotifier 'HITD', type 1 at the weapon owner
    {0x178283, "item_hit_impact"},         // 1781A0: type 4 at the hit point
    {0x178345, "item_hit_owner"},          //         type 2 at the owner
    {0x1784E1, "item_hit_impact_b"},       //         second entity class, type 4
    {0x17860A, "item_hit_owner_b"},        //         type 1/2 at the owner
    {0x263160, "npc_melee_target"},        // 262F90: NPC melee, type 1 at its target
    {0x2631ED, "npc_melee_self"},          //         type 1 at itself
    {0x2636A4, "npc_melee2_target"},       // 2632E0
    {0x263729, "npc_melee2_self"},
    {0x282F91, "noise_tracking"},          // 282D90: player array [0] only (AI frame 3D4F30 -> body+3AD0)
    {0x3C7701, "footstep"},                // 3C71B0: every character of the 3CC2E0 pass
    {0x4468D7, "motion_tracker_blip"},     // 4467D0: player array [0] only, Play_Motion_Tracker_Blip
    // The host's republication of a client's own tracker noise for its copy (npc_hearing.cpp relay).
    {0xFFFF0000, "relay_motion_tracker_blip"},
    {0xFFFF0001, "relay_noise_tracking"},
    {0xFFFF0002, "friend_gunshot"},        // the friend fired and its copy did not (own_acts.h)
};
inline const char* ProducerName(uint32_t rva) {
    for (const auto& p : Producers) if (p.rva == rva) return p.name;
    return "other";
}

// Role of a stimulus source by script pair.
inline Role PairRole(uint32_t a, uint32_t b, const uint32_t local[2], const uint32_t copy[2],
                     const uint32_t (*npcs)[2], unsigned npcCount) {
    if (!a && !b) return RoleOther;
    if (local && (local[0] || local[1]) && a == local[0] && b == local[1]) return RoleLocal;
    if (copy && (copy[0] || copy[1]) && a == copy[0] && b == copy[1]) return RoleCopy;
    for (unsigned i = 0; npcs && i < npcCount; ++i)
        if ((npcs[i][0] || npcs[i][1]) && a == npcs[i][0] && b == npcs[i][1]) return RoleNpc;
    return RoleOther;
}
// Role of a stimulus source by body.
inline Role BodyRole(uintptr_t body, uintptr_t local, uintptr_t copy, const uintptr_t* npcs, unsigned npcCount) {
    if (!body) return RoleOther;
    if (body == local) return RoleLocal;
    if (body == copy) return RoleCopy;
    for (unsigned i = 0; npcs && i < npcCount; ++i) if (npcs[i] && npcs[i] == body) return RoleNpc;
    return RoleOther;
}

}  // namespace aimp::npc_hearing
