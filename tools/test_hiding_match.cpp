// Which cupboard or trolley the own player got into (src/game/player_hiding_match.h), and the state of a place nobody knows.
#include "../src/game/player_hiding_match.h"
#include "../src/game/player_hiding_kill_state.h"
#include <cassert>
#include <cstdio>
#include <cstring>
namespace hm = aimp::player_hiding_match;
namespace cat = aimp::player_hiding_catalog;
using aimp::PlayerHidingPhase;
constexpr uint32_t High = 0xDEF5FEC9u, Low = 0x57E3ABD8u;

static aimp::entity_path::Path Place(uint32_t owner, uint32_t branch) {
    aimp::entity_path::Path p; p.count = 4; const uint32_t ids[] = {1, 2, owner, branch}; std::memcpy(p.ids.data(), ids, sizeof(ids)); return p;
}
int main() {
    // The branch tells the kind. The level's own shared instance is no place, and an owner's other branch is never started.
    const auto* cupboard = hm::OwnerOf(Place(0x26CBFDCBu, High), High); const auto* trolley = hm::OwnerOf(Place(0x39D94935u, Low), Low);
    assert(cupboard && trolley && cupboard != trolley);
    assert(!hm::OwnerOf(Place(0x26CBFDCBu, Low), Low) && !hm::OwnerOf(Place(0x39D94935u, High), High) && !hm::OwnerOf(Place(0x26CBFDCBu, High), Low));
    assert(!hm::OwnerOf(Place(0xEFB20D17u, High), High));

    // HAB_AIRPORT: the door at (19.447, 23.249, -64.335) facing +x, the anchor the command carried, and the
    // neighbour 2 m beside it. Found although the shared instance is EFB20D17's.
    const float door[12] = {0, 0, 1, 19.447f, 0, 1, 0, 23.249f, -1, 0, 0, -64.335f}, marker[3] = {19.947f, 24.749f, -65.085f};
    float beside[12]; std::memcpy(beside, door, sizeof(door)); beside[11] += 2.f;
    hm::Pick a; a.See(4, *cupboard, beside, marker); a.See(5, *cupboard, door, marker);
    assert(a.Index() == 5 && a.hits == 1 && a.candidates == 2 && !std::strcmp(a.Method(), "owner_offset"));
    // TECH_COMMS spot 17 and its neighbour, turned the other way: the offset read back there.
    float local[3]; hm::Local(door, marker, local); assert(hm::Apart(local, cupboard->local) < .01f);
    // Nothing at the offset: the nearest of that kind within 2.5 m, unverified; beyond it, none.
    const float off[3] = {19.947f, 24.749f, -66.f}, far[3] = {40, 24, -65}; hm::Pick b; b.See(5, *cupboard, door, off);
    assert(b.Index() == 5 && !std::strcmp(b.Method(), "nearest_owner_unverified")); hm::Pick c; c.See(5, *cupboard, door, far); assert(c.Index() == -1);

    // A place the catalogue does not know: a valid state of its own, one place from enter to exit, and never a cupboard of the kill.
    aimp::PlayerHidingState s; s.revision = 1; assert(aimp::PlayerHidingStateValid(s));
    auto in = s; in.revision = 2; in.phase = PlayerHidingPhase::Enter; in.path = cat::Unlisted(); in.matrix[0] = in.matrix[5] = in.matrix[10] = 1; in.invisible = true;
    assert(cat::IsUnlisted(in.path) && cat::Index(in.path) < 0 && aimp::PlayerHidingStateFollows(s, in));
    auto idle = in; idle.revision = 3; idle.phase = PlayerHidingPhase::Idle; assert(aimp::PlayerHidingStateFollows(in, idle));
    auto other = idle; other.path = cat::Paths()[0]; assert(aimp::PlayerHidingStateValid(other) && !aimp::PlayerHidingStateFollows(in, other));
    auto bad = in; bad.path.ids[0] ^= 1; assert(!aimp::PlayerHidingStateValid(bad)); bad = in; bad.path.ids[3] = 7; assert(!aimp::PlayerHidingStateValid(bad));
    aimp::hiding_kill::Event kill; kill.revision = kill.sequence = 1; kill.hidingRevision = 3; kill.alienIncarnation = 1; kill.variant = aimp::hiding_kill::PulloutVariant;
    kill.alienPath.count = 1; kill.alienPath.ids[0] = 9; kill.hiding = other; assert(aimp::hiding_kill::Valid(kill)); kill.hiding = idle; assert(!aimp::hiding_kill::Valid(kill));
    std::printf("hiding match PASS\n"); return 0;
}
