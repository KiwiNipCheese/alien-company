// Places promised to characters that are not made yet (src/game/spawn_guard.h).
#include "game/spawn_guard.h"
#include <cassert>
#include <cstdio>
#include <vector>
using namespace aimp::spawn_guard;
namespace {
// The engine as far as it matters here: 18 places, entities that ask once a frame, bodies made `load` ms after the yes. Returns how many bodies found no cell.
struct Engine {
    uint32_t free = 18, lost = 0, made = 0, mostRecords = 0; bool guard = true; uint32_t load = 100; Promises promises;
    struct Record { uint32_t id, at; bool made; unsigned row; }; std::vector<Record> records; unsigned waiting = 0; uint32_t nextId = 1; bool used[kRecords]{};
    unsigned Row() { for (unsigned i = 0; i < kRecords; ++i) if (!used[i]) { used[i] = true; return i; } assert(false); return 0; }
    void Request(uint32_t now) { records.push_back({nextId++, now, false, Row()}); }
    void Frame(uint32_t now) {
        for (unsigned n = waiting; n; --n) {
            uint32_t promised = 0; for (auto& r : records) if (!r.made) promised += promises.Counts(r.row, r.id, now);
            if (guard ? !Room(free, 1, promised) : !free) continue;
            --waiting; Request(now); }
        for (auto& r : records) if (!r.made && now - r.at >= load) { if (!free) { if (guard) continue; ++lost; r.made = true; continue; } --free; r.made = true; ++made; }
    }
    void Remove(unsigned n) { for (auto& r : records) if (n && r.made && used[r.row]) { used[r.row] = false; r.id = 0; ++free; --n; } }
};
}
int main() {
    assert(Room(1, 1, 0) && !Room(0, 1, 0) && !Room(9, 1, 9) && Room(10, 1, 9) && !Room(3, 5, 0) && Room(18, 1, 0));
    for (const bool guard : {false, true}) {      // 9 there, 15 asked for in one frame: without the guard six bodies find no cell, the game crashes at the first
        Engine e; e.guard = guard; e.free = 9; e.waiting = 15; uint32_t t = 1000; for (; t < 5000; t += 33) e.Frame(t);
        if (!guard) { assert(e.lost == 6); continue; }
        assert(!e.lost && e.made == 9 && e.waiting == 6 && !e.free);
        e.Remove(4); for (; t < 9000; t += 33) e.Frame(t); assert(!e.lost && e.made == 13 && e.waiting == 2);
        e.Remove(6); for (; t < 13000; t += 33) e.Frame(t); assert(!e.lost && e.made == 15 && !e.waiting && e.free == 4); }
    {   // The partner's copy never asks: its request takes a place that was promised to a character of the level. One of them waits at the making, nobody is lost.
        Engine e; e.free = 2; e.waiting = 2; e.Frame(0); e.Request(10); uint32_t t = 33; for (; t < 3000; t += 33) e.Frame(t);
        assert(!e.lost && e.made == 2 && !e.waiting && !e.free); e.Remove(1); for (; t < 6000; t += 33) e.Frame(t); assert(!e.lost && e.made == 3); }
    {   // Models that never come keep a place for 20 s, no longer; when they do come after all, that body waits.
        Engine e; e.free = 1; e.load = 40000; e.waiting = 1; e.Frame(5); e.waiting = 1; e.load = 40000; uint32_t t = 38; for (; t < 5 + kPromiseMs - 40; t += 33) e.Frame(t); assert(e.waiting == 1);
        for (; t < 5 + kPromiseMs + 100; t += 33) e.Frame(t); assert(!e.waiting && e.records.size() == 2);
        e.load = 0; for (; t < 60000; t += 33) e.Frame(t); assert(!e.lost && e.made == 1); }
    {   // A row that is used again is another promise; the clock's turn makes no difference.
        Promises p; assert(p.Counts(3, 7, 0xFFFFFF00u) && p.Counts(3, 7, 0xFFFFFF00u + kPromiseMs - 1) && !p.Counts(3, 7, 0xFFFFFF00u + kPromiseMs)); assert(p.Counts(3, 8, 100) && p.Age(3, 8, 600) == 500 && !p.Age(3, 7, 600)); }
    {   // Thirteen more in the same frame: their messages are no records yet.
        Filed f; for (uint32_t id = 11; id < 24; ++id) { assert(f.Count(100, [](uint32_t) { return false; }) == id - 11); f.Add(id, 100); }
        assert(f.Count(133, [](uint32_t id) { return id < 20; }) == 4 && f.Count(133, [](uint32_t) { return false; }) == 4 && f.Count(100 + Filed::kOnItsWayMs, [](uint32_t) { return false; }) == 0);
        for (uint32_t id = 0; id < 40; ++id) f.Add(id, 5000 + id); assert(f.Count(5050, [](uint32_t) { return false; }) == kRecords); assert(f.Count(5050, [](uint32_t id) { return id >= 4; }) == 0); }
    {   Clearing c; assert(c.Due(0) && !c.Due(100) && !c.Due(499) && c.Due(500) && !c.Due(900) && c.Due(1000)); }
    std::puts("spawn guard: ok"); return 0;
}
