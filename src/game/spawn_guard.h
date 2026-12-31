#pragma once
#include <cstdint>
#include <string>

// More characters asked for at once than there are free places ([game] spawn_guard, default 1; both machines).
//
// The engine has 18 places for characters. A Character entity whose script says "spawn" asks once a frame (91D60): is one free (38A730)? If not, a dead body is
// cleared away (399350) and the entity asks again, for as long as it takes. But nobody keeps the place it was promised: the request goes out as a message
// (397490), which becomes a record later in the frame (3B7A10); the record waits until its models are loaded (3A76E0) and says so, by a message again; and only
// that one makes the body (3D3B50 -> 3D0470). Until then every other entity gets the same yes, and the first body too many takes an empty cell: the game crashes
// at 3D0546 (15 asked for in one frame with 9 free, untouched tables). In co-op the partner's copy and the second Alien take places
// the level counted on.
//
// Two places, both the engine's own way of waiting:
//   the question (38A730)   what is promised and not made yet does not count as free. The entity is told what the 19th is always told, and asks again next frame.
//   the making (3A76E0)     a record whose models are there waits while those that have said so already will take every free place: a request that never asked
//                           (the partner's copy), and a promise so old that it no longer counted above.
// Pure (tools/test_spawn_guard.cpp).
namespace aimp::spawn_guard {
constexpr unsigned kRecords = 36;               // [manager+230], 1D0h each
constexpr uint32_t kPromiseMs = 20000;          // a request whose models never come must not keep a place for good
constexpr uint32_t kClearMs = 500;              // one dead body at a time makes room
struct Promises {
    struct Row { uint32_t id = 0, since = 0; bool seen = false; } rows[kRecords];
    // A record that is asked for and not made yet. True: it still has a right to a place.
    bool Counts(unsigned index, uint32_t id, uint32_t now) {
        if (index >= kRecords) return true;
        auto& r = rows[index];
        if (!r.seen || r.id != id) { r = {id, now, true}; return true; }
        return now - r.since < kPromiseMs;
    }
    uint32_t Age(unsigned index, uint32_t id, uint32_t now) const { return index < kRecords && rows[index].seen && rows[index].id == id ? now - rows[index].since : 0; }
};
// Requests that are out and not a record yet.
struct Filed {
    static constexpr uint32_t kOnItsWayMs = 1000;       // it arrives in the same frame or the next; one that is made and gone again unseen is not waited for
    struct Row { uint32_t id = 0, at = 0; bool used = false; } rows[kRecords];
    void Add(uint32_t id, uint32_t now) {
        Row* to = &rows[0]; for (auto& r : rows) if (!r.used) { to = &r; break; } else if (now - r.at > now - to->at) to = &r;
        *to = {id, now, true}; }
    template<class Known> uint32_t Count(uint32_t now, Known known) {
        uint32_t n = 0; for (auto& r : rows) if (r.used) { if (now - r.at >= kOnItsWayMs || known(r.id)) r.used = false; else ++n; }
        return n; }
};
// free: the engine's own count. promised: records that still get a body out of it.
constexpr bool Room(uint32_t free, uint32_t asked, uint32_t promised) { return free >= asked && free - asked >= promised; }
struct Clearing {
    uint32_t at = 0; bool any = false;
    bool Due(uint32_t now) { if (any && now - at < kClearMs) return false; any = true; at = now; return true; }
};
}
namespace aimp {
void SpawnGuardInstall(uintptr_t base);
std::string SpawnGuardJson();
}
