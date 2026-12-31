#include "game/npc_hearing_model.h"
#include <cassert>
#include <cstdio>
#include <cstring>

using namespace aimp::npc_hearing;

int main() {
    const uint32_t local[2] = {0x2FF722B2, 0x0A00A0A0}, copy[2] = {0x2FF722B2, 0x0A00A0A1};
    const uint32_t npcs[2][2] = {{0x1C3460B3, 0x26685B31}, {0xB360341C, 0x183B2F86}};
    // Pairs: the two players, an NPC, nothing, an unknown entity.
    assert(PairRole(local[0], local[1], local, copy, npcs, 2) == RoleLocal);
    assert(PairRole(copy[0], copy[1], local, copy, npcs, 2) == RoleCopy);
    assert(PairRole(npcs[1][0], npcs[1][1], local, copy, npcs, 2) == RoleNpc);
    assert(PairRole(0, 0, local, copy, npcs, 2) == RoleOther);
    assert(PairRole(0x20F717C3, 0x86BB2D71, local, copy, npcs, 2) == RoleOther);
    // Without a bound copy (all-zero pair) nothing is the copy, a zero pair is never a player.
    const uint32_t none[2] = {0, 0};
    assert(PairRole(copy[0], copy[1], local, none, npcs, 2) == RoleOther);
    assert(PairRole(0, 0, none, none, nullptr, 0) == RoleOther);
    // Bodies.
    const uintptr_t bodies[2] = {0x3000, 0x4000};
    assert(BodyRole(0x1000, 0x1000, 0x2000, bodies, 2) == RoleLocal);
    assert(BodyRole(0x2000, 0x1000, 0x2000, bodies, 2) == RoleCopy);
    assert(BodyRole(0x4000, 0x1000, 0x2000, bodies, 2) == RoleNpc);
    assert(BodyRole(0x5000, 0x1000, 0x2000, bodies, 2) == RoleOther);
    assert(BodyRole(0, 0, 0, bodies, 2) == RoleOther);
    assert(BodyRole(0x2000, 0x1000, 0, bodies, 2) == RoleOther);
    // Observer kinds: Alien 1, Android 2, humans 3..9, the rest other.
    assert(KindIndex(1) == 0 && KindIndex(2) == 1 && KindIndex(3) == 2 && KindIndex(9) == 2 && KindIndex(0) == 3 && KindIndex(99) == 3);
    // The producer table names every publisher call site this build hooks around; unknown sites are "other".
    assert(!std::strcmp(ProducerName(0x3C7701), "footstep"));
    assert(!std::strcmp(ProducerName(0x178180), "weapon_notifier_shot"));
    assert(!std::strcmp(ProducerName(0x282F91), "noise_tracking"));
    assert(!std::strcmp(ProducerName(0x4468D7), "motion_tracker_blip"));
    assert(!std::strcmp(ProducerName(0x123456), "other"));
    for (const auto& p : Producers) assert(std::strcmp(p.name, "other") && !std::strcmp(ProducerName(p.rva), p.name));
    assert(!std::strcmp(TypeName(0), "movement") && !std::strcmp(TypeName(1), "combat") && !std::strcmp(TypeName(7), "?"));
    assert(!std::strcmp(RoleName(RoleCopy), "copy") && !std::strcmp(RoleName(9), "?"));
    std::puts("npc_hearing_model: ok");
    return 0;
}
