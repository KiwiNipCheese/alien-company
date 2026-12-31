#pragma once
#include <cmath>
#include <cstdint>
#include "game/entity_path.h"

// Which cupboard or trolley the own player got into. The decision, without the engine.
//
// Every cupboard (Hiding_Door) and trolley (Hiding_Trolley) holds a Hiding_logic_common authored with is_shared, so a level has ONE live
// instance of it. That instance carries the id of whichever owner the engine made it for: a cupboard's in TECH_COMMS and TECH_HUB, the
// level's own "Hiding_logic_shared" (EFB20D17) in HAB_AIRPORT. For a while only owners with that same id were considered, so no
// cupboard of HAB_AIRPORT was ever found, and the partner never learned that its friend hides.
// What tells the kind is the branch: a cupboard publishes its PositionMarker_1 as "HidingPosHigh", which starts High; a trolley publishes
// "HidingPosLow", which starts LowMoFo. The marker's place in the owner's own frame tells which one (356 places in the 17 session levels,
// each found exactly once: tools/trigger-manifest/hiding_places.py --check).
namespace aimp::player_hiding_match {
struct Owner { uint32_t id, branch; float local[3]; };
inline constexpr Owner Owners[] = {
    {0x26CBFDCBu, 0xDEF5FEC9u, {.749681f, 1.5f, .5f}},          // Hiding_Door, High
    {0x39D94935u, 0x57E3ABD8u, {.00791883f, 1.03096f, .331763f}},   // Hiding_Trolley, LowMoFo
};
inline constexpr float kOffset = .1f, kNearest = 2.5f;

// The owner of a catalogue path [.., owner, branch] that `branch` can have been started for, or nullptr.
inline const Owner* OwnerOf(const entity_path::Path& path, uint32_t branch) {
    if (path.count < 3 || path.ids[path.count - 1] != branch) return nullptr;
    for (const auto& o : Owners) if (o.id == path.ids[path.count - 2] && o.branch == branch) return &o;
    return nullptr;
}
// `marker` in the frame of the 3x4 `m` (translation in the fourth column, the columns are the axes).
inline void Local(const float m[12], const float marker[3], float out[3]) {
    const float d[3] = {marker[0] - m[3], marker[1] - m[7], marker[2] - m[11]};
    for (unsigned c = 0; c < 3; ++c) out[c] = d[0] * m[c] + d[1] * m[4 + c] + d[2] * m[8 + c];
}
inline float Apart(const float a[3], const float b[3]) {
    const float x = a[0] - b[0], y = a[1] - b[1], z = a[2] - b[2]; return std::sqrt(x * x + y * y + z * z);
}
// The best of the candidates: the one whose own marker it is, else the nearest (unverified) within reach.
struct Pick {
    int offsetIndex = -1, nearIndex = -1; float offsetError = kOffset, nearDistance = kNearest; unsigned candidates = 0, hits = 0;
    void See(int index, const Owner& owner, const float m[12], const float marker[3]) {
        ++candidates; float local[3]; Local(m, marker, local);
        const float error = Apart(local, owner.local), distance = Apart(local, Owner{}.local);
        if (error < kOffset) { ++hits; if (error < offsetError) { offsetError = error; offsetIndex = index; } }
        if (distance <= nearDistance) { nearDistance = distance; nearIndex = index; }
    }
    int Index() const { return offsetIndex >= 0 ? offsetIndex : nearIndex; }
    const char* Method() const { return offsetIndex >= 0 ? "owner_offset" : nearIndex >= 0 ? "nearest_owner_unverified" : "none"; }
};
}
