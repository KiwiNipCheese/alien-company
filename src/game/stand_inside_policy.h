#pragma once
#include "game/join_arrival_policy.h"
#include <cmath>
#include <cstdint>
#include <cstring>

// May a downed player stand up beside its partner, or has a door shut the way since ([net] stand_up_inside)? Pure (tools/test_stand_inside.cpp); game/stand_inside.cpp
// runs it. Five rooms of the campaign lock behind the first player and open only from the inside: with the one player that was
// in there put back outside, the story stood still. Such a player stands up where it fell.
//
// The floor a standing player can walk on (the engine's navmesh, join_arrival_policy.h Snap: a shut door is not in it) is followed from the place of the fall outwards. The
// rooms in question are small, so that ends soon. It reaches the partner, or grows beyond kCells: the ordinary return. It ends: the way is shut, and only a door on its
// edge that was LOCKED WHILE THIS GAME LOOKED ON counts as the reason. A door that is shut but not locked is walked through. Anything else (a ladder, a lift, a door
// that was locked from the start): undecided, the ordinary return.
namespace aimp::stand_inside {
using join_arrival::Vec;
constexpr float kStep = 0.6f, kRise = 0.55f, kDoorM = 2.4f, kThereM = 1.3f, kThereRise = 1.6f;
constexpr unsigned kCells = 9000,      // Kuhlman's ward has 5123 of them
     kDoors = 160;
constexpr uint32_t kLookMs = 2500, kFreeMs = 3000;
constexpr Vec kExtent{0.12f, 0.6f, 0.12f}, kStart{0.6f, 1.5f, 0.6f}, kBeyond{0.5f, 1.0f, 0.5f};
struct Door { Vec at; bool known = false, shut = false, locked = false, since = false; };      // since: this game saw it become locked
// One door, looked at again and again. Locked "since" only if it was unlocked for a while before: after a load the door sync replays a door that has been locked all along
// as unlocked, shut, locked, within a second (SCI_HOSPITALUPPER).
struct Lock {
    bool known = false, locked = false, since = false; uint32_t freeAt = 0;
    bool Step(bool isLocked, uint32_t now) {      // true: it has just locked
        bool became = false;
        if (!isLocked) { if (!known || locked) freeAt = now; since = false; }
        else if (known && !locked && now - freeAt >= kFreeMs) since = became = true;
        known = true; locked = isLocked; return became; }
};
enum class Way : uint8_t { None, Looking, Open, Shut, Undecided };
inline const char* Name(Way w) { switch (w) { case Way::Looking: return "looking"; case Way::Open: return "open"; case Way::Shut: return "shut"; case Way::Undecided: return "undecided"; default: return "none"; } }

struct Flood {
    Way way = Way::None; const char* reason = "none"; int door = -1; unsigned count = 0, next = 0, probes = 0;
    Vec to{}; Door doors[kDoors]; unsigned doorCount = 0;
    Vec cells[kCells]; uint16_t table[16384]; bool bridged[kDoors]{};
    static uint32_t Key(Vec p) {
        const int x = int(std::floor(p.x / kStep + 0.5f)), z = int(std::floor(p.z / kStep + 0.5f)), y = int(std::floor(p.y / 1.5f + 0.5f));
        return uint32_t(x) * 73856093u ^ uint32_t(z) * 19349663u ^ uint32_t(y) * 83492791u; }
    static bool Same(Vec a, Vec b) { return std::fabs(a.x - b.x) < kStep * 0.5f && std::fabs(a.z - b.z) < kStep * 0.5f && std::fabs(a.y - b.y) < 1.2f; }
    bool Add(Vec p) {      // false: known, or full
        for (uint32_t h = Key(p) * 2654435761u >> 18, n = 0; n < 16384; ++n, h = (h + 1) & 16383) {
            if (!table[h]) { if (count >= kCells) return false; cells[count++] = p; table[h] = uint16_t(count); return true; }
            if (Same(cells[table[h] - 1], p)) return false; }
        return false; }
    bool There(Vec p) const { return join_arrival::HDist(p, to) <= kThereM && std::fabs(p.y - to.y) <= kThereRise; }
    void End(Way w, const char* why) { way = w; reason = why; }
    template<class Snap> void Begin(Vec from, Vec partner, const Door* list, unsigned n, Snap&& snap) {
        std::memset(table, 0, sizeof(table)); std::memset(bridged, 0, sizeof(bridged)); count = next = probes = 0; door = -1; to = partner;
        doorCount = n > kDoors ? kDoors : n; for (unsigned i = 0; i < doorCount; ++i) doors[i] = list[i];
        Vec at; probes = 2; if (!snap(from, kStart, at)) return End(Way::Undecided, "no_floor_where_it_fell");
        if (Vec q; snap(partner, kStart, q)) to = q;
        End(Way::Looking, "looking"); Add(at); }
    // `budget` navmesh questions at most.
    template<class Snap> void Step(Snap&& snap, unsigned budget) {
        while (way == Way::Looking && budget >= 9) {
            if (next >= count) break;
            const Vec c = cells[next++];
            if (There(c)) return End(Way::Open, "it_leads_to_the_partner");
            const float dx[4] = {kStep, -kStep, 0, 0}, dz[4] = {0, 0, kStep, -kStep};
            for (unsigned k = 0; k < 4; ++k) {
                // The cells stay on one lattice: the floor is asked for there, not where the last answer was.
                const Vec want{(std::floor(c.x / kStep + 0.5f)) * kStep + dx[k], c.y, (std::floor(c.z / kStep + 0.5f)) * kStep + dz[k]}, half{(c.x + want.x) * 0.5f, c.y, (c.z + want.z) * 0.5f};
                Vec a, b; budget -= 1; ++probes; if (!snap(half, kExtent, a) || std::fabs(a.y - c.y) > kRise) continue;
                budget -= 1; ++probes; if (!snap(Vec{want.x, a.y, want.z}, kExtent, b) || std::fabs(b.y - a.y) > kRise) continue;
                Add(b); }
            for (unsigned i = 0; i < doorCount; ++i) {
                const auto& d = doors[i]; if (!d.known || bridged[i] || join_arrival::HDist(d.at, c) > kDoorM || std::fabs(d.at.y - c.y) > 2.f) continue;
                if (d.shut && d.locked) { if (d.since && door < 0) door = int(i); continue; }
                // Shut, not locked: through it, to the other side at the same distance.
                Vec q; budget -= 1; ++probes;
                if (snap(Vec{2 * d.at.x - c.x, c.y, 2 * d.at.z - c.z}, kBeyond, q) && Add(q)) bridged[i] = true;      // from aside it is the wall: the next place asks again
                if (!budget) break; }
            if (count >= kCells) return End(Way::Open, "too_large_for_a_shut_room");
        }
        if (way == Way::Looking && next >= count) { if (door >= 0) End(Way::Shut, "a_door_was_locked_since"); else End(Way::Undecided, "it_ends_without_a_door_that_was_locked_since"); }
    }
};
}  // namespace aimp::stand_inside
