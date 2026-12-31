#pragma once
#include <cstdint>
#include <string>

// The own player's own things, on either PC (a host without flashlight and motion tracker up to its save and quit).
//
// Its light. A weapon controller holds two temporary entities: Player_Torch_Light (+156C) and Equipment\Medipen (+1570). The friend's
// copy used to be built with the ids of the OWN player's (request +4/+8). Retail's teardown of a controller (3AC7C0) marks both entities
// for destruction (+2D bit 0): every removal of a copy inside a running world put the own player's flashlight out for good, and its
// construction (39DE70) sent the burning one "hide". The copy's request names no entity any more (kNoEntity: the lookup 5225A0 finds
// nothing and 39DE70 leaves both out). A light that is gone all the same (a save made in that state keeps the dead id: no light after the
// load either) is built anew here, with the calls 39DE70 makes for a player without one.
//
// Its hands. "Take the item out" (inventory +3BE9) with no item in slot 9 and none on its way: the restore of an inventory (3AA270) asks
// for it and builds the item's graph, the item reports in a moment later (GIVE_TO_PLAYER) and is drawn. One that never reports in leaves
// the mark: 27A590 refuses the motion tracker's button while it stands, and with slot 9 selected 27EDE0 refuses aiming too, until a pick
// in the item menu ends it. After kEmptyMs of it the mark goes, and an empty slot 9 gives way to the last weapon (or to nothing).
namespace aimp {
namespace own_equipment {
constexpr uint32_t kNoEntity = 0xFFFFFFFFu;
constexpr uint32_t kDeadMs = 1000, kBuildAgainMs = 10000, kEmptyMs = 3000;
constexpr unsigned kBuildsPerWorld = 5;
// Pure (tools/test_own_equipment.cpp): how long something has been true without a break; true once after `ms`.
struct Lasts {
    uint32_t since = 0;
    bool Step(bool is, uint32_t now, uint32_t ms) {
        if (!is) { since = 0; return false; }
        if (!since) { since = now ? now : 1; return ms == 0; }
        return uint32_t(now - since) >= ms;
    }
};
struct Hands {
    uint32_t slot = 10, drawn = 0, item = 0, current = 0, pending = 0, pendingFlag = 0, asked = 10, redraw = 0;   // item: slot 9's runtime
    bool busy = false;      // an authored action, a menu, a scene: the selection does not run
    bool Empty() const { return !drawn && !item && !pendingFlag && asked == 10 && !busy && (slot == 9 || redraw); }
};
struct Rebuild {
    uint32_t generation = 0, last = 0; unsigned built = 0; Lasts dead;
    bool Step(bool gone, uint32_t world, uint32_t now) {
        if (world != generation) *this = Rebuild{world};
        if (!dead.Step(gone, now, kDeadMs) || built >= kBuildsPerWorld || (last && uint32_t(now - last) < kBuildAgainMs)) return false;
        last = now ? now : 1; ++built; dead = {}; return true;
    }
};
}
void OwnEquipmentPhase(uintptr_t base, void* manager, unsigned mode);
std::string OwnEquipmentJson();
void OwnEquipmentTwin(bool dead);   // twin only: the own light is marked for destruction and not built anew, until dead = false
void OwnEquipmentTwinHands(bool stuck);   // twin only: slot 9 out with nothing in it and the take-out mark set (the live state), left so until stuck = false
}
